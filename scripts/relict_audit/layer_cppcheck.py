"""Layer C (part 2): cppcheck with each TU's exact defines and include paths.

In-source cppcheck suppressions are ignored (no --inline-suppr): the only
suppression mechanism is relict-audit-allow, applied uniformly by the pipeline.
cppcheck stops analyzing a file on syntaxError, unknownMacro and internal
errors, so those ids are treated as parse failures that degrade the layer.
"""

from __future__ import annotations

import os
import time
from concurrent.futures import ThreadPoolExecutor

from .model import Finding, run_bounded

PARSE_FAILURE_IDS = {"syntaxError", "unknownMacro", "internalAstError", "cppcheckError",
                     "internalError", "preprocessorErrorDirective", "instantiationError",
                     "AssignmentIntegerToAddress_internal"}
INFO_IDS = {"missingInclude", "missingIncludeSystem", "checkersReport", "normalCheckLevelMaxBranches",
            "toomanyconfigs", "unmatchedSuppression", "noValidConfiguration"}
# Class-design lint reported at "warning" level. Measured on this tree: hundreds of
# hits per TU (duplInheritedMember 732 in six TUs) with no memory-safety signal;
# uninitMemberVar is wrong for Gecko's zeroing operator new, and real uninitialized
# reads are found path-sensitively by clang core.uninitialized and GCC -Wuninitialized.
NOISE_IDS = {"duplInheritedMember", "uninitMemberVar", "uninitMemberVarPrivate",
             "uninitDerivedMemberVar", "uninitDerivedMemberVarPrivate", "operatorEqVarError",
             "noOperatorEq", "noCopyConstructor", "noDestructor", "copyCtorAndEqOperator",
             "operatorEqRetRefThis", "missingOverride", "funcArgNamesDifferent", "passedByValue"}

SEVERITY_BY_ID = {
    "arrayIndexOutOfBounds": "high", "arrayIndexOutOfBoundsCond": "high", "bufferAccessOutOfBounds": "high",
    "outOfBounds": "high", "negativeIndex": "high", "negativeMemoryAllocationSize": "high",
    "insecureCmdLineArgs": "high", "invalidscanf": "high", "bufferNotZeroTerminated": "high",
    "doubleFree": "high", "deallocuse": "high", "deallocret": "high", "useAfterFree": "high",
    "mismatchAllocDealloc": "high", "deallocDealloc": "high", "returnDanglingLifetime": "high",
    "danglingLifetime": "high", "invalidLifetime": "high", "danglingTemporaryLifetime": "high",
    "danglingTempReference": "high", "autoVariables": "high", "returnAddressOfAutoVariable": "high",
    "returnLocalVariable": "high", "uninitvar": "high", "uninitdata": "high", "uninitStructMember": "high",
    "legacyUninitvar": "high", "memsetClass": "medium", "memsetClassReference": "medium",
    "integerOverflow": "medium", "integerOverflowCond": "medium", "shiftTooManyBits": "medium",
    "shiftTooManyBitsSigned": "medium", "shiftNegative": "medium", "pointerOutOfBounds": "medium",
    "pointerOutOfBoundsCond": "medium", "nullPointer": "medium", "nullPointerRedundantCheck": "medium",
    "nullPointerArithmetic": "medium", "nullPointerDefaultArg": "medium", "ctunullpointer": "medium",
    "invalidFunctionArg": "medium", "invalidFunctionArgStr": "medium", "wrongPrintfScanfArgNum": "medium",
    "terminateStrncpy": "medium", "sizeofwithsilentarraypointer": "medium", "sizeofDivisionMemfunc": "medium",
    "sizeArgumentAsChar": "medium", "memleak": "low", "memleakOnRealloc": "medium", "resourceLeak": "low",
    "leakReturnValNotUsed": "low", "publicAllocationError": "low", "unsafeClassCanLeak": "low",
    "AssignmentAddressToInteger": "medium", "CastAddressToIntegerAtReturn": "medium",
    "CastIntegerToAddressAtReturn": "medium", "AssignmentIntegerToAddress": "medium",
    "va_list_usedBeforeStarted": "high", "va_start_subsequentCalls": "medium",
}
DEFAULT_BY_SEVERITY = {"error": "high", "warning": "medium", "portability": "low"}


def cppcheck_args(tool, tu, cfg_file: str) -> list:
    std = "c++03"
    if tu.is_c:
        std = "c89"
        for a in tu.args:
            if a.startswith("-std=") and ("99" in a or "11" in a):
                std = "c99"
    cmd = [tool.path, "-q", "--enable=warning,portability", "--std=" + std,
           "--platform=" + ("win32A" if tu.platform == "win32" else "unix64"),
           "--library=posix", "--library=" + cfg_file, "--max-configs=1", "--check-level=normal",
           "--error-exitcode=0", "--suppress=missingIncludeSystem",
           "--template={file}\t{line}\t{column}\t{severity}\t{id}\t{message}",
           "--language=" + ("c" if tu.is_c else "c++")]
    # cppcheck cannot parse GCC labels-as-values (`&&label`, `goto *p`), which
    # js/src/jsinterp.c selects with __GNUC__ >= 3 (JS_THREADED_INTERP). __GNUC__
    # is therefore left undefined, so cppcheck analyzes the non-GCC configuration:
    # the switch-based interpreter that the VC6 / Win95 build ships. The GCC
    # configuration is covered by Layer B and clang-tidy.
    cmd += ["-D__extension__="]
    if tu.platform == "win32":
        cmd += ["--library=windows", "-D_WIN32", "-DWIN32", "-DXP_WIN"]
        # cppcheck 2.13 aborts with internalAstError on a functional cast to a pointer
        # typedef applied to a member call, `LPBYTE( url.get() )` (upstream
        # xpfe/bootstrap/nsNativeAppSupportWin.cpp; reproduced in a 4-line file).
        # This function-like macro rewrites only that form to the identical C-style
        # cast; `LPBYTE` used as a type is never followed by `(` and stays untouched.
        cmd += ["-DLPBYTE(x)=((LPBYTE)(x))"]
    else:
        cmd += ["-D__linux__", "-D__x86_64__"]
    args = tu.args[1:]
    i = 0
    while i < len(args):
        a = args[i]
        if a.startswith(("-D", "-U")) and len(a) > 2:
            cmd.append(a)
        elif a in ("-D", "-U") and i + 1 < len(args):
            cmd.append(a + args[i + 1])
            i += 1
        elif a.startswith("-I") and len(a) > 2:
            # dist/include/system_wrappers/*.h exist only to wrap system headers in
            # `#pragma GCC visibility` and reach the real header with #include_next,
            # which cppcheck's preprocessor does not implement: through them it
            # silently loses jpeglib.h, zlib.h, png.h and the rest. The visibility
            # pragma is GCC-only, like gcc_hidden.h below, so the wrappers are skipped.
            if not a.rstrip("/").endswith("/system_wrappers"):
                cmd.append(a)
        elif a == "-include" and i + 1 < len(args):
            if not args[i + 1].endswith("gcc_hidden.h"):
                cmd.append("--include=" + args[i + 1])
            i += 1
        i += 1
    return cmd + [tu.source]


def parse_output(out: str, tu, mapper) -> tuple:
    findings, errors = [], []
    for line in out.splitlines():
        parts = line.split("\t")
        if len(parts) != 6:
            continue
        path, ln, col, sev, cid, msg = parts
        if cid in INFO_IDS or cid in NOISE_IDS or sev in ("information", "style", "performance"):
            continue
        if cid in PARSE_FAILURE_IDS:
            errors.append("%s:%s %s %s" % (path, ln, cid, msg))
            continue
        findings.append(Finding(
            layer="C", tool="cppcheck", rule=cid,
            severity=SEVERITY_BY_ID.get(cid, DEFAULT_BY_SEVERITY.get(sev, "low")),
            path=mapper(path, tu.directory) if path else tu.path, line=int(ln or 0), col=int(col or 0),
            message=msg, platform=tu.platform, extra={"tu": tu.path}))
    return findings, errors


def run_layer(tus: list, tool, cfg_file: str, mapper, jobs: int, timeout: int, mem_mb: int, log) -> tuple:
    if not tool:
        return [], {"status": "NOT RUN", "tool": "", "detail": "cppcheck not found (see --install-help)"}
    t0 = time.time()

    def one(tu):
        rc, out, st = run_bounded(cppcheck_args(tool, tu, cfg_file), cwd=tu.directory,
                                  env=tool.env, timeout=timeout, mem_mb=mem_mb)
        f, errs = parse_output(out, tu, mapper)
        if st != "ok":
            errs.append("%s after %ss" % (st, timeout))
        elif rc != 0:
            errs.append("cppcheck exit %d: %s" % (rc, out.strip()[-300:]))
        return tu, f, errs

    findings, failures = [], {}
    with ThreadPoolExecutor(max_workers=jobs) as ex:
        for tu, f, errs in ex.map(one, tus):
            findings.extend(f)
            if errs:
                failures[tu.path] = errs[:5]
                log("  C cppcheck parse failure: %s (%s)" % (tu.path, errs[0][:160]))
    return findings, {"status": "DEGRADED" if failures else "PASS", "tool": tool.version,
                      "tus": len(tus), "failures": failures, "seconds": round(time.time() - t0, 1)}
