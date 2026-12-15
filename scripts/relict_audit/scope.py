"""Resolve what to analyze: fork-modified files and lines relative to a base."""

from __future__ import annotations

import json
import os
import re
import subprocess

HUNK_RE = re.compile(r"^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@")
ALL_LINES = None  # sentinel: every line of the file is in scope


def load_config(repo: str) -> dict:
    with open(os.path.join(repo, "scripts", "data", "static_audit", "config.json"), encoding="utf-8") as fp:
        return json.load(fp)


def git(repo: str, *args: str) -> tuple:
    p = subprocess.run(["git", "-C", repo] + list(args), stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def ref_exists(repo: str, ref: str) -> bool:
    return git(repo, "rev-parse", "--verify", "--quiet", ref + "^{commit}")[0] == 0


def resolve_base(repo: str, spec: str, cfg: dict) -> tuple:
    """Return (sha, description) for a base spec: 'upstream', 'nightly', or any git ref."""
    if spec == "upstream":
        up = cfg["upstream"]
        if ref_exists(repo, up["remote_ref"]):
            rc, out, _ = git(repo, "merge-base", "HEAD", up["remote_ref"])
            if rc == 0:
                return out.strip(), "merge-base(HEAD, %s)" % up["remote_ref"]
        if ref_exists(repo, up["base_commit"]):
            return up["base_commit"], "recorded upstream base %s" % up["base_commit"][:10]
        raise SystemExit("cannot resolve upstream base: neither %s nor %s exists"
                         % (up["remote_ref"], up["base_commit"]))
    if not ref_exists(repo, spec):
        raise SystemExit("base ref %r does not exist" % spec)
    rc, out, err = git(repo, "merge-base", "HEAD", spec)
    if rc != 0:
        raise SystemExit("git merge-base HEAD %s failed: %s" % (spec, err.strip()))
    return out.strip(), "merge-base(HEAD, %s)" % spec


def parse_diff_lines(diff_text: str) -> dict:
    """Parse `git diff -U0` output into {path: set(new-side line numbers)}."""
    result = {}
    current = None
    for line in diff_text.splitlines():
        if line.startswith("+++ "):
            target = line[4:].strip()
            if target == "/dev/null":
                current = None
            else:
                current = target[2:] if target.startswith("b/") else target
                result.setdefault(current, set())
            continue
        if current is None:
            continue
        m = HUNK_RE.match(line)
        if m:
            start = int(m.group(1))
            count = int(m.group(2)) if m.group(2) is not None else 1
            result[current].update(range(start, start + count))
    return result


def changed_lines(repo: str, base_sha: str, exts: tuple) -> dict:
    """Changed lines between base and the working tree (committed, staged, unstaged, untracked)."""
    rc, out, err = git(repo, "diff", "-U0", "--no-color", "--no-ext-diff", "-M", base_sha, "--")
    if rc != 0:
        raise SystemExit("git diff failed: %s" % err.strip())
    lines = {p: s for p, s in parse_diff_lines(out).items() if p.endswith(exts)}
    rc, out, _ = git(repo, "ls-files", "--others", "--exclude-standard")
    if rc == 0:
        for p in out.splitlines():
            if p.endswith(exts):
                lines[p] = ALL_LINES
    return lines


def files_under(repo: str, paths: list, exts: tuple) -> dict:
    """All tracked and untracked source files under the given paths, every line in scope."""
    result = {}
    for args in (["ls-files", "--"], ["ls-files", "--others", "--exclude-standard", "--"]):
        rc, out, err = git(repo, *(args + list(paths)))
        if rc != 0:
            raise SystemExit("git ls-files failed: %s" % err.strip())
        for p in out.splitlines():
            if p.endswith(exts):
                result[p] = ALL_LINES
    return result


def classify(path: str, cfg: dict) -> tuple:
    """Return (tier, origin) for a repo-relative path."""
    if path.startswith(cfg["canary_dir"]):
        return 1, "canary"
    tiers = cfg["tiers"]
    if any(path.startswith(p) for p in tiers["tier3"]):
        tier = 3
    elif any(path.startswith(p) for p in tiers["tier1"]):
        tier = 1
    else:
        tier = 2
    base = os.path.basename(path)
    if any(path.startswith(p) for p in cfg["vendored"]):
        origin = "vendored"
    elif tier == 3 or base.startswith("test_") or "/tests/" in path:
        origin = "test-harness"
    else:
        origin = "fork"
    return tier, origin


class Scope:
    """Which files and lines are in scope; findings outside are context only."""

    def __init__(self, mode: str, files: dict, base_desc: str = "", base_sha: str = ""):
        self.mode = mode            # lines, files, paths, canary
        self.files = files          # path -> set(lines) or ALL_LINES
        self.base_desc = base_desc
        self.base_sha = base_sha

    def has_file(self, path: str) -> bool:
        return path in self.files

    def in_scope(self, path: str, line: int) -> bool:
        if path not in self.files:
            return False
        lines = self.files[path]
        if lines is ALL_LINES or self.mode != "lines":
            return True
        return line in lines

    def tus(self, cfg: dict) -> list:
        exts = tuple(cfg["tu_exts"])
        return sorted(p for p in self.files if p.endswith(exts))

    def headers(self, cfg: dict) -> list:
        exts = tuple(cfg["tu_exts"])
        return sorted(p for p in self.files if not p.endswith(exts))


def build_scope(repo: str, cfg: dict, base_spec: str, mode: str, paths: list) -> Scope:
    exts = tuple(cfg["source_exts"])
    if paths:
        return Scope("paths", files_under(repo, paths, exts), "explicit paths: " + " ".join(paths))
    sha, desc = resolve_base(repo, base_spec, cfg)
    files = changed_lines(repo, sha, exts)
    canary = cfg["canary_dir"]
    files = {p: s for p, s in files.items() if not p.startswith(canary)
             and os.path.isfile(os.path.join(repo, p))}
    if mode == "files":
        files = {p: ALL_LINES for p in files}
    return Scope(mode, files, desc, sha)
