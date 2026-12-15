"""Layer C (part 1): clang-tidy with the Clang Static Analyzer, or plain
`clang --analyze` when clang-tidy is absent (path-sensitive coverage stays on).

Only high-signal bug and security checks run. Style, readability, modernize-*
(C++11+ advice that conflicts with the C++98 / VC6 contract) and Annex K
"use *_s functions" advice (absent from the Win95 MSVCRT) are excluded.
"""

from __future__ import annotations

import re
import time
from concurrent.futures import ThreadPoolExecutor

from .compdb import clang_args
from .model import Finding, run_bounded

CHECKS = [
    "-*",
    "clang-analyzer-core.*", "clang-analyzer-unix.*", "clang-analyzer-security.*",
    "clang-analyzer-cplusplus.*", "clang-analyzer-valist.*",
    "clang-analyzer-optin.portability.UnixAPI",
    "clang-analyzer-alpha.unix.cstring.OutOfBounds", "clang-analyzer-alpha.unix.cstring.BufferOverlap",
    "clang-analyzer-alpha.unix.cstring.NotNullTerminated", "clang-analyzer-alpha.security.ReturnPtrRange",
    "-clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling",
    "-clang-analyzer-security.insecureAPI.rand",
    "-clang-analyzer-cplusplus.Move", "-clang-analyzer-cplusplus.PureVirtualCall",
    "bugprone-*",
    # Style or idiom checks that only add noise on 2006-era Gecko code:
    "-bugprone-easily-swappable-parameters", "-bugprone-reserved-identifier",
    "-bugprone-macro-parentheses", "-bugprone-narrowing-conversions", "-bugprone-branch-clone",
    "-bugprone-assignment-in-if-condition", "-bugprone-switch-missing-default-case",
    "-bugprone-inc-dec-in-conditions", "-bugprone-redundant-branch-condition",
    "-bugprone-forward-declaration-namespace", "-bugprone-dynamic-static-initializers",
    "-bugprone-integer-division", "-bugprone-exception-escape", "-bugprone-empty-catch",
    "-bugprone-multi-level-implicit-pointer-conversion", "-bugprone-casting-through-void",
    "-bugprone-suspicious-include", "-bugprone-suspicious-string-compare",
    "-bugprone-virtual-near-miss", "-bugprone-parent-virtual-call",
    "-bugprone-non-zero-enum-to-bool-conversion", "-bugprone-unhandled-exception-at-new",
    "-bugprone-easily-swappable-parameters", "-bugprone-unchecked-optional-access",
    "-bugprone-lambda-function-name", "-bugprone-unused-local-non-trivial-variable",
    "-bugprone-copy-constructor-init",
    # Annex K replacements (memcpy_s, strcpy_s) do not exist on Win95 MSVCRT; Layer D
    # reports unbounded functions with portable advice (PR_snprintf, PL_strncpyz).
    "-bugprone-unsafe-functions",
    "cert-err34-c", "cert-err52-cpp", "cert-err60-cpp", "cert-mem57-cpp", "cert-str34-c",
]

# Checker -> severity. First matching prefix wins; message refinements below.
SEVERITY = [
    ("clang-analyzer-security.insecureAPI.gets", "critical"),
    ("clang-analyzer-security.insecureAPI.strcpy", "high"),
    ("clang-analyzer-security.insecureAPI", "medium"),
    ("clang-analyzer-alpha.unix.cstring", "high"),
    ("clang-analyzer-alpha.security", "high"),
    ("clang-analyzer-unix.Malloc", "high"),
    ("clang-analyzer-unix.MismatchedDeallocator", "high"),
    ("clang-analyzer-cplusplus.NewDeleteLeaks", "low"),
    ("clang-analyzer-cplusplus.NewDelete", "high"),
    ("clang-analyzer-cplusplus.ArrayDelete", "high"),
    ("clang-analyzer-cplusplus.InnerPointer", "high"),
    ("clang-analyzer-cplusplus.PlacementNew", "high"),
    ("clang-analyzer-core.StackAddressEscape", "high"),
    ("clang-analyzer-core.uninitialized", "high"),
    ("clang-analyzer-core.UndefinedBinaryOperatorResult", "medium"),
    ("clang-analyzer-core.NullDereference", "medium"),
    ("clang-analyzer-core.CallAndMessage", "medium"),
    ("clang-analyzer-core.NonNullParamChecker", "medium"),
    ("clang-analyzer-core.BitwiseShift", "medium"),
    ("clang-analyzer-core.DivideZero", "medium"),
    ("clang-analyzer-core.VLASize", "high"),
    ("clang-analyzer-core", "medium"),
    ("clang-analyzer-unix.cstring", "medium"),
    ("clang-analyzer-unix", "medium"),
    ("clang-analyzer-valist", "medium"),
    ("clang-analyzer-optin", "low"),
    ("clang-analyzer", "medium"),
    ("bugprone-not-null-terminated-result", "high"),
    ("bugprone-misplaced-operator-in-strlen-in-alloc", "high"),
    ("bugprone-misplaced-pointer-arithmetic-in-alloc", "high"),
    ("bugprone-sizeof-expression", "high"),
    ("bugprone-undefined-memory-manipulation", "medium"),
    ("bugprone-implicit-widening-of-multiplication-result", "medium"),
    ("bugprone-signed-char-misuse", "medium"),
    ("bugprone-suspicious-realloc-usage", "medium"),
    ("bugprone-too-small-loop-variable", "medium"),
    ("bugprone-macro-repeated-side-effects", "medium"),
    ("bugprone-unhandled-self-assignment", "low"),
    ("bugprone-suspicious-memory-comparison", "medium"),
    ("bugprone-infinite-loop", "low"),
    ("bugprone-incorrect-roundings", "low"),
    ("bugprone", "low"),
    ("cert-str34-c", "medium"),
    ("cert-err34-c", "low"),
    ("cert", "low"),
]

DIAG_RE = re.compile(r"^(?P<file>[^:\s][^:]*):(?P<line>\d+):(?P<col>\d+):\s+(?P<kind>warning|error):\s+"
                     r"(?P<msg>.*?)\s+\[(?P<check>[^\]]+)\]$")


def severity_for(check: str, msg: str) -> str:
    low = msg.lower()
    if "leak" in low and check.startswith(("clang-analyzer-unix.Malloc", "clang-analyzer-cplusplus")):
        return "low"
    if check.startswith("clang-analyzer-core") and ("uninitialized" in low or "garbage" in low):
        return "high"
    for prefix, sev in SEVERITY:
        if check.startswith(prefix):
            return sev
    return "low"


def tidy_cmd(tidy, tu, compdb_dir: str) -> list:
    cmd = [tidy.path, "-p", compdb_dir, "--checks=" + ",".join(CHECKS),
           "--allow-enabling-analyzer-alpha-checkers", "--header-filter=.*", "--quiet",
           "--extra-arg=-w", "--extra-arg=-Wno-everything"]
    if tidy.extra.get("resource_dir"):
        cmd.append("--extra-arg=-resource-dir=" + tidy.extra["resource_dir"])
    return cmd + [tu.source]


ANALYZER_CHECKERS = ",".join([
    "core", "unix", "cplusplus", "security", "valist", "alpha.unix.cstring.OutOfBounds",
    "alpha.unix.cstring.BufferOverlap", "alpha.unix.cstring.NotNullTerminated",
    "alpha.security.ReturnPtrRange",
])
ANALYZER_OFF = "security.insecureAPI.DeprecatedOrUnsafeBufferHandling,security.insecureAPI.rand,cplusplus.Move"


def analyze_cmd(clang, tu) -> list:
    args = clang_args(tu)
    args[0] = clang.path  # the clang driver picks C or C++ from the source extension
    return args + ["--analyze", "-w", "-Xclang", "-analyzer-output=text",
                   "-Xclang", "-analyzer-checker=" + ANALYZER_CHECKERS,
                   "-Xclang", "-analyzer-disable-checker=" + ANALYZER_OFF,
                   "-o", "/dev/null", tu.source]


def parse_output(out: str, tu, mapper, tool: str) -> tuple:
    findings, errors = [], []
    seen = set()
    for line in out.splitlines():
        m = DIAG_RE.match(line)
        if not m:
            if ": error: " in line or ": fatal error: " in line:
                errors.append(line.strip())
            continue
        aliases = m.group("check").split(",")
        check = aliases[0]  # clang-tidy joins aliased checks; suppressions name the first
        if tool == "clang-analyzer" and not check.startswith("clang-analyzer-"):
            check = "clang-analyzer-" + check
        if m.group("kind") == "error" or check.startswith("clang-diagnostic"):
            if m.group("kind") == "error":
                errors.append(line.strip())
            continue
        path = mapper(m.group("file"), tu.directory)
        key = (path, m.group("line"), check, m.group("msg"))
        if key in seen:
            continue
        seen.add(key)
        findings.append(Finding(
            layer="C", tool=tool, rule=check, severity=severity_for(check, m.group("msg")),
            path=path, line=int(m.group("line")), col=int(m.group("col")),
            message=m.group("msg").strip(), platform=tu.platform,
            extra={"tu": tu.path, "aliases": aliases[1:]} if len(aliases) > 1 else {"tu": tu.path}))
    return findings, errors


def run_layer(tus: list, compdb_dirs: dict, tidy, clang, mapper, jobs: int, timeout: int,
              mem_mb: int, log) -> tuple:
    t0 = time.time()
    if not tidy and not clang:
        return [], {"status": "NOT RUN", "tool": "", "detail": "neither clang-tidy nor clang found"}
    tool = "clang-tidy" if tidy else "clang-analyzer"

    def one(tu):
        if tidy:
            cmd = tidy_cmd(tidy, tu, compdb_dirs["clang/" + tu.platform])
        else:
            cmd = analyze_cmd(clang, tu)
        rc, out, st = run_bounded(cmd, cwd=tu.directory, timeout=timeout, mem_mb=mem_mb)
        f, errs = parse_output(out, tu, mapper, tool)
        if st != "ok":
            errs.append("%s after %ss" % (st, timeout))
        elif rc != 0 and not errs and tool == "clang-analyzer":
            errs.append("clang exit %d: %s" % (rc, out.strip()[-300:]))
        return tu, f, errs

    findings, failures = [], {}
    with ThreadPoolExecutor(max_workers=jobs) as ex:
        for tu, f, errs in ex.map(one, tus):
            findings.extend(f)
            if errs:
                failures[tu.path] = errs[:5]
                log("  C %s parse failure: %s (%s)" % (tool, tu.path, errs[0][:160]))
    return findings, {
        "status": "DEGRADED" if failures else "PASS",
        "tool": tidy.version if tidy else clang.version + " (--analyze fallback: clang-tidy not found)",
        "tus": len(tus), "failures": failures, "seconds": round(time.time() - t0, 1),
    }
