"""--canary: prove every layer fires on planted bugs inside real Gecko compile contexts."""

from __future__ import annotations

import json
import os
import re

from . import pipeline
from .model import SEV_RANK
from .scope import ALL_LINES, Scope

TOLERANCE = 1


def load(repo: str, cfg: dict) -> tuple:
    cdir = os.path.join(repo, cfg["canary_dir"])
    with open(os.path.join(cdir, "expectations.json"), encoding="utf-8") as fp:
        exp = json.load(fp)
    markers = {}
    for name in sorted(os.listdir(cdir)):
        if not name.endswith((".c", ".cpp")):
            continue
        with open(os.path.join(cdir, name), encoding="utf-8") as fp:
            for i, line in enumerate(fp, 1):
                for m in re.finditer(r"RELICT-CANARY:([\w-]+)", line):
                    markers[m.group(1)] = (cfg["canary_dir"] + "/" + name, i)
    return exp, markers


def evaluate(exp: dict, markers: dict, result: dict, fail_on: str, cfg: dict) -> tuple:
    """Return (ok, report lines, matrix)."""
    lines, ok = [], True
    findings = result["findings"]
    threshold = SEV_RANK[fail_on]
    ran = [k for k in ("B", "C-clang", "C-cppcheck", "D") if result["layers"].get(k, {}).get("status")
           not in (None, "NOT RUN")]
    fired = {k: 0 for k in ran}
    matrix = []
    for bug in exp["bugs"]:
        bid = bug["id"]
        if bid not in markers:
            lines.append("FAIL  %-26s marker RELICT-CANARY:%s missing from sources" % (bid, bid))
            ok = False
            continue
        path, line = markers[bid]
        hits = [f for f in findings if f.path == path and abs(f.line - line) <= TOLERANCE]
        gating = [f for f in hits if SEV_RANK.get(f.severity, 0) >= threshold and not f.suppressed]
        layers_hit = sorted({("C-clang" if f.tool in ("clang-tidy", "clang-analyzer") else
                              "C-cppcheck" if f.tool == "cppcheck" else f.layer) for f in hits})
        for k in layers_hit:
            if k in fired:
                fired[k] += 1
        need = set(bug.get("require_rules", []))
        missing = need - {f.rule for f in hits}
        good = bool(gating) and not missing
        ok &= good
        matrix.append((bid, bug["class"], layers_hit, sorted({"%s:%s" % (f.tool, f.rule) for f in gating})))
        lines.append("%s  %-26s %-48s line %-4d detected by [%s]%s" % (
            "PASS" if good else "FAIL", bid, bug["class"][:48], line, ", ".join(layers_hit) or "none",
            "" if gating else "  NO GATING FINDING" + ("" if not missing else "")))
        if missing:
            lines.append("      missing required rules: %s" % ", ".join(sorted(missing)))
    lines.append("")
    for k in ran:
        good = fired[k] > 0
        ok &= good
        lines.append("%s  layer %-10s fired on %d planted bug(s)" % ("PASS" if good else "FAIL", k, fired[k]))
    for name in exp.get("clean_files", []):
        p = cfg["canary_dir"] + "/" + name
        bad = [f for f in findings if f.path == p and SEV_RANK.get(f.severity, 0) >= threshold]
        ok &= not bad
        lines.append("%s  negative control %s: %d gating finding(s)%s" % (
            "PASS" if not bad else "FAIL", name, len(bad),
            "".join("\n      %s:%d [%s/%s] %s" % (f.path, f.line, f.tool, f.rule, f.message[:100]) for f in bad)))
    for k, st in result["layers"].items():
        if st.get("failures"):
            ok = False
            lines.append("FAIL  layer %s had parse/tool failures on canary TUs: %s" % (k, sorted(st["failures"])))
    a = result["layers"].get("A", {})
    if a.get("gaps_unexpected"):
        ok = False
        lines.append("FAIL  canary TUs without compile commands: %s" % sorted(a["gaps_unexpected"]))
    return ok, lines, matrix


def run(repo: str, cfg: dict, opts, log, platforms: list) -> tuple:
    exp, markers = load(repo, cfg)
    cdir = cfg["canary_dir"]
    files = {"%s/%s" % (cdir, n): ALL_LINES for n in sorted(os.listdir(os.path.join(repo, cdir)))
             if n.endswith((".c", ".cpp"))}
    all_ok, out = True, []
    results = {}
    base_out = opts.out
    for plat in platforms:
        opts.out = os.path.join(base_out, plat)
        scope = Scope("canary", dict(files), "canary fixtures (%s)" % cdir)
        log("== canary on %s (C flags from %s, C++ flags from %s)" % (
            plat, exp["templates"]["c"], exp["templates"]["cxx"]))
        res = pipeline.run(repo, cfg, scope, opts, log, canary=(plat, exp["templates"]))
        ok, lines, matrix = evaluate(exp, markers, res, opts.fail_on, cfg)
        mand = [b for b in exp.get("mandatory_classes", []) if b not in markers]
        if mand:
            ok = False
            lines.append("FAIL  mandatory classes without markers: %s" % mand)
        results[plat] = (res, ok, lines, matrix)
        out.append("=== canary platform %s: %s (pipeline verdict on planted bugs: %s, %d gating findings)"
                   % (plat, "PASS" if ok else "FAIL", res["verdict"], res["gating"]))
        out += ["  " + l for l in lines]
        all_ok &= ok
    opts.out = base_out
    return all_ok, out, results
