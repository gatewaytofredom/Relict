"""Findings, severities, triage priority, suppressions, and report writers."""

from __future__ import annotations

import hashlib
import json
import os
import re
import resource
import signal
import subprocess
from dataclasses import asdict, dataclass, field

SEVERITIES = ("note", "low", "medium", "high", "critical")
SEV_RANK = {s: i for i, s in enumerate(SEVERITIES)}

# Triage priority: severity score plus an exposure adjustment by code tier.
_SEV_SCORE = {"critical": 5, "high": 4, "medium": 3, "low": 2, "note": 0}
_TIER_ADJ = {1: 1, 2: 0, 3: -2}
PRIORITIES = ("P0-critical", "P1-high", "P2-medium", "P3-low")

# One suppression syntax for every layer, applied by this pipeline (never by the
# individual tools): an exact rule id plus a written justification, on the finding
# line or the line directly above it.
ALLOW_RE = re.compile(r"relict-audit-allow\(([^)]*)\)\s*(?::\s*(.*?))?\s*(?:\*/|$)")
MIN_JUSTIFICATION = 12


@dataclass
class Finding:
    layer: str          # "A" compile db, "B" compiler, "C" analyzers, "D" patterns, "P" pipeline
    tool: str
    rule: str
    severity: str
    path: str           # repo-relative when inside the repo, else absolute
    line: int
    message: str
    col: int = 0
    platform: str = "linux"
    tier: int = 2
    origin: str = "fork"        # fork, vendored, test-harness, canary, upstream
    in_scope: bool = False      # on a changed line (or whole file in file/paths scope)
    gating: bool = False
    suppressed: bool = False
    justification: str = ""
    priority: str = ""
    extra: dict = field(default_factory=dict)

    def key(self) -> tuple:
        return (self.path, self.line, self.tool, self.rule, self.message)

    def fingerprint(self) -> str:
        norm = re.sub(r"\d+", "N", self.message)
        raw = "%s|%s|%s|%s" % (self.path, self.tool, self.rule, norm)
        return hashlib.sha1(raw.encode("utf-8")).hexdigest()[:16]


def compute_priority(f: Finding) -> str:
    score = _SEV_SCORE.get(f.severity, 0) + _TIER_ADJ.get(f.tier, 0)
    if score >= 5:
        return PRIORITIES[0]
    if score == 4:
        return PRIORITIES[1]
    if score == 3:
        return PRIORITIES[2]
    return PRIORITIES[3]


def parse_allow_comments(text: str) -> dict:
    """Map line number -> list of (rule, justification) from relict-audit-allow comments."""
    out = {}
    for lineno, line in enumerate(text.splitlines(), 1):
        if "relict-audit-allow" not in line:
            continue
        for m in ALLOW_RE.finditer(line):
            out.setdefault(lineno, []).append((m.group(1).strip(), (m.group(2) or "").strip()))
    return out


def allow_is_valid(rule: str, justification: str) -> bool:
    if not rule or any(ch in rule for ch in "*?, ") or rule.lower() in ("all", "any"):
        return False
    return len(justification) >= MIN_JUSTIFICATION


def apply_suppressions(findings: list, read_text) -> list:
    """Mark findings covered by a valid relict-audit-allow; return new findings for bad ones."""
    cache = {}
    problems = []
    for f in findings:
        if f.path not in cache:
            text = read_text(f.path)
            cache[f.path] = parse_allow_comments(text) if text else {}
        allows = cache[f.path]
        for ln in (f.line, f.line - 1):
            for rule, just in allows.get(ln, []):
                if rule == f.rule and allow_is_valid(rule, just):
                    f.suppressed = True
                    f.justification = just
    for path, allows in cache.items():
        for ln, entries in allows.items():
            for rule, just in entries:
                if not allow_is_valid(rule, just):
                    problems.append(Finding(
                        layer="D", tool="relict-patterns", rule="relict-suppression-invalid",
                        severity="high", path=path, line=ln,
                        message="relict-audit-allow needs one exact rule id and a justification of at "
                                "least %d characters (got rule=%r)" % (MIN_JUSTIFICATION, rule)))
    return problems


# --------------------------------------------------------------------------- runner

_ACTIVE = set()     # process groups of running analyzers, killed on SIGTERM/SIGINT


def kill_active() -> None:
    for pgid in list(_ACTIVE):
        try:
            os.killpg(pgid, signal.SIGKILL)
        except OSError:
            pass


def install_signal_cleanup() -> None:
    """Analyzers run in their own sessions; make sure they die with the audit."""
    def handler(signum, frame):
        kill_active()
        raise SystemExit(128 + signum)
    for sig in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
        signal.signal(sig, handler)


def run_bounded(cmd, cwd=None, env=None, timeout=600, mem_mb=0):
    """Run cmd with a wall-clock timeout and optional address-space cap.

    Returns (returncode, output, status) where status is ok, timeout, or oserror.
    The child gets its own process group so a timeout kills every descendant.
    """
    def _limit():
        if mem_mb:
            lim = mem_mb * 1024 * 1024
            resource.setrlimit(resource.RLIMIT_AS, (lim, lim))

    try:
        proc = subprocess.Popen(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                preexec_fn=_limit, start_new_session=True)
    except OSError as exc:
        return 127, str(exc), "oserror"
    _ACTIVE.add(proc.pid)
    try:
        out, _ = proc.communicate(timeout=timeout)
        return proc.returncode, out.decode("utf-8", "replace"), "ok"
    except subprocess.TimeoutExpired:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except OSError:
            pass
        out, _ = proc.communicate()
        return 124, out.decode("utf-8", "replace"), "timeout"
    finally:
        _ACTIVE.discard(proc.pid)


# --------------------------------------------------------------------------- writers

def write_json(path: str, meta: dict, layers: dict, findings: list) -> None:
    data = {"meta": meta, "layers": layers,
            "findings": [dict(asdict(f), fingerprint=f.fingerprint()) for f in findings]}
    with open(path, "w", encoding="utf-8") as fp:
        json.dump(data, fp, indent=1, sort_keys=True)


_SARIF_LEVEL = {"critical": "error", "high": "error", "medium": "warning", "low": "note", "note": "note"}


def write_sarif(path: str, meta: dict, findings: list) -> None:
    runs = {}
    for f in findings:
        run = runs.setdefault(f.tool, {"rules": {}, "results": []})
        run["rules"].setdefault(f.rule, {"id": f.rule})
        res = {
            "ruleId": f.rule,
            "level": _SARIF_LEVEL.get(f.severity, "warning"),
            "message": {"text": f.message},
            "locations": [{"physicalLocation": {
                "artifactLocation": {"uri": f.path, "uriBaseId": "SRCROOT"},
                "region": {"startLine": max(1, f.line), "startColumn": max(1, f.col or 1)}}}],
            "partialFingerprints": {"relictAudit/v1": f.fingerprint()},
            "properties": {"severity": f.severity, "priority": f.priority, "layer": f.layer,
                           "inScope": f.in_scope, "gating": f.gating, "origin": f.origin,
                           "platform": f.platform},
        }
        if f.suppressed:
            res["suppressions"] = [{"kind": "inSource", "justification": f.justification}]
        run["results"].append(res)
    doc = {
        "$schema": "https://json.schemastore.org/sarif-2.1.0.json",
        "version": "2.1.0",
        "runs": [{
            "tool": {"driver": {"name": tool, "rules": sorted(r["rules"].values(), key=lambda x: x["id"])}},
            "originalUriBaseIds": {"SRCROOT": {"uri": "file://%s/" % meta.get("repo", "")}},
            "results": r["results"],
        } for tool, r in sorted(runs.items())],
    }
    with open(path, "w", encoding="utf-8") as fp:
        json.dump(doc, fp, indent=1, sort_keys=True)


def format_finding(f: Finding) -> str:
    flag = "GATE" if f.gating else ("supp" if f.suppressed else ("diff" if f.in_scope else "ctx "))
    return "%-11s %-8s %s %s:%d [%s/%s] %s" % (
        f.priority, f.severity, flag, f.path, f.line, f.tool, f.rule, f.message)
