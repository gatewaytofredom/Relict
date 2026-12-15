"""Layer B: security diagnostics from the real compiler (GCC or MinGW GCC).

Each TU is recompiled with its exact build flags, minus every -W/-O/-pedantic
flag, plus a fixed security warning set at -O2 (the middle-end warnings such as
-Warray-bounds, -Wstringop-overflow and -Wuse-after-free need optimization).
Output goes to /dev/null: nothing is written to any tree. Only diagnostics
tagged with a flag in SEVERITY are reported; a non-Werror `error:` is a parse
failure and degrades the layer.
"""

from __future__ import annotations

import os
import re
import time
from concurrent.futures import ThreadPoolExecutor

from .model import Finding, run_bounded

COMMON = [
    "-Wformat=2", "-Wformat-security", "-Werror=format-security", "-Wformat-overflow=2",
    "-Wformat-truncation=1", "-Warray-bounds=2", "-Wstringop-overflow=2", "-Wstringop-overread",
    "-Wstringop-truncation", "-Wuninitialized", "-Wmaybe-uninitialized", "-Wreturn-type",
    "-Wshift-overflow=2", "-Wshift-count-overflow", "-Wshift-count-negative", "-Wshift-negative-value",
    "-Wimplicit-fallthrough=3", "-Wuse-after-free=3", "-Wfree-nonheap-object", "-Wmismatched-dealloc",
    "-Wdangling-pointer=2", "-Walloc-zero", "-Wvla", "-Walloca", "-Wnull-dereference",
    "-Wsizeof-pointer-memaccess", "-Wsizeof-pointer-div", "-Wsizeof-array-argument", "-Wrestrict",
    "-Wtautological-compare", "-Warray-parameter=2",
]
CXX_ONLY = ["-Wmismatched-new-delete", "-Wdelete-incomplete", "-Wclass-memaccess"]

SEVERITY = {
    "format-security": "high", "format-nonliteral": "medium", "format-overflow": "high",
    "format-truncation": "low", "format": "medium", "format-extra-args": "low", "format-y2k": "note",
    "array-bounds": "high", "stringop-overflow": "high", "stringop-overread": "high",
    "stringop-truncation": "medium", "uninitialized": "high", "maybe-uninitialized": "medium",
    "return-type": "high", "shift-overflow": "medium", "shift-count-overflow": "medium",
    "shift-count-negative": "medium", "shift-negative-value": "low", "implicit-fallthrough": "low",
    "use-after-free": "high", "free-nonheap-object": "high", "mismatched-dealloc": "high",
    "mismatched-new-delete": "high", "delete-incomplete": "medium", "dangling-pointer": "high",
    "alloc-zero": "medium", "alloc-size-larger-than": "medium", "vla": "medium", "alloca": "medium",
    "null-dereference": "medium", "sizeof-pointer-memaccess": "high", "sizeof-pointer-div": "high",
    "sizeof-array-argument": "high", "restrict": "medium", "tautological-compare": "low",
    "array-parameter": "low", "class-memaccess": "medium",
    # default-on diagnostics with memory-safety relevance
    "int-conversion": "medium", "incompatible-pointer-types": "medium",
    "builtin-declaration-mismatch": "low", "pointer-to-int-cast": "medium",
    "int-to-pointer-cast": "medium",
}

DIAG_RE = re.compile(r"^(?P<file>[^:\s][^:]*):(?P<line>\d+):(?:(?P<col>\d+):)?\s+"
                     r"(?P<kind>warning|error|fatal error):\s+(?P<msg>.*?)(?:\s+\[(?P<flag>-W[^\]]+)\])?$")
STRIP_PREFIX = ("-W", "-O", "-pedantic", "-w", "-fno-delete-null-pointer-checks",
                "-fdiagnostics-color", "-fsanitize")


def gcc_args(tu) -> list:
    keep = [a for a in tu.args[1:] if not a.startswith(STRIP_PREFIX) or a.startswith("-Wl,")]
    flags = COMMON + ([] if tu.is_c else CXX_ONLY)
    return ([tu.args[0]] + keep + flags +
            ["-O2", "-S", "-o", "/dev/null", "-fno-diagnostics-color", "-fdiagnostics-show-option",
             "-fno-diagnostics-show-caret", tu.source])


def parse_output(out: str, tu, mapper) -> tuple:
    findings, parse_errors = [], []
    for line in out.splitlines():
        m = DIAG_RE.match(line)
        if not m:
            continue
        flag = (m.group("flag") or "")
        kind = m.group("kind")
        if kind != "warning" and not flag.startswith("-Werror="):
            parse_errors.append(line.strip())
            continue
        name = flag.replace("-Werror=", "").replace("-W", "", 1).split("=")[0]
        if name not in SEVERITY:
            continue
        findings.append(Finding(
            layer="B", tool="mingw-gcc" if tu.platform == "win32" else "gcc",
            rule="W" + name, severity=SEVERITY[name], path=mapper(m.group("file"), tu.directory),
            line=int(m.group("line")), col=int(m.group("col") or 0), message=m.group("msg").strip(),
            platform=tu.platform, extra={"tu": tu.path}))
    return findings, parse_errors


def run_layer(tus: list, mapper, jobs: int, timeout: int, mem_mb: int, log) -> tuple:
    """Return (findings, status dict)."""
    t0 = time.time()

    def one(tu):
        rc, out, st = run_bounded(gcc_args(tu), cwd=tu.directory, timeout=timeout, mem_mb=mem_mb)
        f, perr = parse_output(out, tu, mapper)
        if st != "ok":
            perr.append("%s after %ss" % (st, timeout))
        elif rc != 0 and not perr and not any(x.rule == "Wformat-security" for x in f):
            perr.append("compiler exit %d without a parsed diagnostic: %s" % (rc, out.strip()[-300:]))
        return tu, f, perr

    findings, failures = [], {}
    with ThreadPoolExecutor(max_workers=jobs) as ex:
        for tu, f, perr in ex.map(one, tus):
            findings.extend(f)
            if perr:
                failures[tu.path] = perr[:5]
                log("  B parse/compile failure: %s (%s)" % (tu.path, perr[0][:160]))
    compilers = sorted({os.path.basename(t.args[0]) for t in tus})
    status = {
        "status": "DEGRADED" if failures else "PASS",
        "tool": ", ".join(compilers), "tus": len(tus), "failures": failures,
        "seconds": round(time.time() - t0, 1),
    }
    return findings, status
