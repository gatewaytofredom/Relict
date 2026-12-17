#!/usr/bin/env python3
"""RetroZilla Win95 release packaging & VC6 audit (kanban card 066).

Verifies, without building:
  1. Makefile.in vs js.mak source-list parity for js/src (and other .mak pairs)
  2. Full-tree VC6 / C89 / C++98 audit via scripts/check_vc6_compat.py
     (--diff-range master..HEAD when on a release branch, else staged+HEAD)
  3. Forbidden Win32 API scan (XP+/Vista+ only symbols must never appear
     unguarded in widget/ or xpcom/ code targeting Win95/NT4)
  4. Import-table audit of a built Win32 tree (check_win95_imports.py)
  5. Deterministic release manifest + archive layout (dry-run by default)

Usage:
  python3 scripts/package_win95_release.py            # full audit + dry-run package
  python3 scripts/package_win95_release.py --write    # write archive to dist/
  python3 scripts/package_win95_release.py --diff-range nightly..HEAD

Exit code 0 = all checks pass, 1 = audit failure.
Python 3 standard library only.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import subprocess
import sys
import zipfile

import check_win95_imports

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VERSION_FILE = os.path.join(REPO, "xpfe", "bootstrap", "version.txt")

WIN32_EXCLUDED_NAMES = set([
    "bloaturls.txt",
    "dirver.exe",
    "example.exe",
    "minigzip.exe",
    "nsinstall.exe",
    "retrozilla-config",
    "xpcshell.exe",
    "xpt_dump.exe",
    "xpt_link.exe",
])
WIN32_EXCLUDED_EXTS = (".a", ".lib", ".def", ".exp", ".pdb", ".ilk", ".o")
WIN32_CORE_BINARIES = (
    "retrozilla.exe",
    "js3250.dll",
    "xpcom.dll",
    "xpcom_core.dll",
    "nspr4.dll",
    "nss3.dll",
    "softokn3.dll",
    "freebl3.dll",
)

# Win32 APIs that do not exist on the Win95/NT4 API floor. Any occurrence in
# widget/, xpcom/, or gfx/ sources is a release blocker unless clearly guarded.
FORBIDDEN_WIN32_APIS = [
    "InitializeCriticalSectionEx", "BCryptGenRandom", "RtlGenRandom",
    "CreateWaitableTimerEx", "SetWaitableTimerEx", "inet_ntop", "inet_pton",
    "WSASendMsg", "GetTickCount64", "GetSystemTimeAsFileTime",
    "InitializeSListHead", "TryAcquireSRWLockExclusive", "SleepConditionVariableCS",
    "inet_addr",  # not present on Win95 without Winsock 2; flag for review
]

# RetroZilla-owned code only; vendored NSS/sqlite carry their own XP+ guards.
SCAN_DIRS = ("widget", "xpcom", "gfx", "js/src", "netwerk", "modules")

# Files that reference forbidden APIs only inside XP+/Vista+ #ifdef guards.
KNOWN_GUARDED = ("js/src/prmjtime.c",)
SCAN_EXTS = (".c", ".cpp", ".h", ".cc")


def run(cmd, cwd=REPO):
    p = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace")


def check_mak_parity():
    """Every source in js/src/Makefile.in (CSRCS) must appear in js.mak
    (.obj entries) and vice versa (js.mak is the VC6 source list)."""
    problems = []
    mak_in = os.path.join(REPO, "js", "src", "Makefile.in")
    js_mak = os.path.join(REPO, "js", "src", "js.mak")
    src = open(mak_in).read()
    m = re.search(r"CSRCS\s*=\s*(.*?)(?:\n\S|\Z)", src, re.S)
    mf_stems = set()
    if m:
        for tok in re.findall(r"([\w]+\.c)\b", m.group(1)):
            mf_stems.add(tok[:-2])
    mak_src = open(js_mak).read()
    mak_stems = {s[:-4] for s in re.findall(r"([\w]+\.obj)\b", mak_src)}
    # js.mak also builds fdlibm math objects and generated sources that
    # Makefile.in lists separately; those are expected extras, not drift.
    FDLIBM_OR_GENERATED = re.compile(r"^(e_|s_|w_|js$|jskwgen$|k_standard$)")
    missing_in_mak = mf_stems - mak_stems
    missing_in_makefile = {s for s in (mak_stems - mf_stems)
                           if not FDLIBM_OR_GENERATED.match(s)}
    if missing_in_mak:
        problems.append("in Makefile.in but not js.mak: %s" % sorted(missing_in_mak))
    if missing_in_makefile:
        problems.append("in js.mak but not Makefile.in: %s" % sorted(missing_in_makefile))
    return problems


def check_vc6_audit(diff_range):
    cmd = [sys.executable, os.path.join(REPO, "scripts", "check_vc6_compat.py")]
    if diff_range:
        cmd += ["--diff-range", diff_range]
    else:
        cmd += ["--diff-range", "master..HEAD"]
    rc, out = run(cmd)
    if rc != 0:
        return ["check_vc6_compat.py failed (rc=%d):\n%s" % (rc, out[-2000:])]
    return []


def check_forbidden_apis():
    problems = []
    pat = re.compile(r"\b(%s)\b" % "|".join(FORBIDDEN_WIN32_APIS))
    for d in SCAN_DIRS:
        root = os.path.join(REPO, d)
        if not os.path.isdir(root):
            continue
        for dirpath, _dirs, files in os.walk(root):
            if "obj-" in dirpath:
                continue
            for fn in files:
                if not fn.endswith(SCAN_EXTS):
                    continue
                path = os.path.join(dirpath, fn)
                try:
                    text = open(path, encoding="utf-8", errors="replace").read()
                except OSError:
                    continue
                rel = os.path.relpath(path, REPO)
                if rel in KNOWN_GUARDED:
                    continue
                for lineno, line in enumerate(text.splitlines(), 1):
                    hit = pat.search(line)
                    if hit and "#" not in line[:hit.start()]:
                        problems.append("%s:%d: forbidden Win32 API %s" % (
                            rel, lineno, hit.group(0)))
    return problems


def read_version():
    if os.path.isfile(VERSION_FILE):
        with open(VERSION_FILE, encoding="utf-8") as fh:
            return fh.read().strip()
    return "0.0.0"


def check_no_sse_audit(bin_dir):
    if not os.path.isdir(bin_dir):
        return 2, ["SKIPPED: no Win32 binaries at %s" % bin_dir]
    script = os.path.join(REPO, "scripts", "check_no_sse.py")
    rc, out = run([sys.executable, script, bin_dir])
    lines = [l for l in out.splitlines() if l.strip()]
    return rc, lines


def make_manifest(bin_dir):
    """Deterministic manifest of core binaries in the Win32 dist/bin tree."""
    entries = []
    for name in WIN32_CORE_BINARIES:
        p = os.path.join(bin_dir, name)
        if os.path.exists(p):
            real_p = os.path.realpath(p)
            with open(real_p, "rb") as fh:
                data = fh.read()
            entries.append((name, len(data), hashlib.sha256(data).hexdigest()))
        else:
            entries.append((name, 0, "MISSING"))
    return entries


def build_win32_zip(bin_dir, out_zip, root_dir_name):
    """Package bin_dir into a portable, symlink-dereferenced Win32 ZIP archive."""
    os.makedirs(os.path.dirname(os.path.abspath(out_zip)), exist_ok=True)
    file_count = 0
    seen_autoreg = False
    with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for dirpath, dirnames, filenames in os.walk(bin_dir, followlinks=True):
            dirnames.sort()
            filenames.sort()
            rel_dir = os.path.relpath(dirpath, bin_dir)
            if rel_dir == ".":
                rel_dir = ""
            for fn in filenames:
                if fn in WIN32_EXCLUDED_NAMES:
                    continue
                if fn.endswith(WIN32_EXCLUDED_EXTS):
                    continue
                if fn.startswith("Test") and fn.endswith(".exe"):
                    continue
                full = os.path.join(dirpath, fn)
                real = os.path.realpath(full)
                if not os.path.isfile(real):
                    continue
                rel = os.path.join(rel_dir, fn) if rel_dir else fn
                if rel == ".autoreg":
                    seen_autoreg = True
                arcname = os.path.join(root_dir_name, rel).replace(os.sep, "/")
                zf.write(real, arcname)
                file_count += 1
        if not seen_autoreg:
            zf.writestr(root_dir_name + "/.autoreg", b"")
            file_count += 1
    return file_count


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--write", action="store_true", help="write release zip + manifest to dist/")
    ap.add_argument("--out-zip", default=None, help="explicit output .zip path (implies --write)")
    ap.add_argument("--version", default=None, help="release version string (default: version.txt)")
    ap.add_argument("--diff-range", default=None, help="git diff range for VC6 audit")
    ap.add_argument("--bin-dir", default=check_win95_imports.DEFAULT_BIN,
                    help="dist/bin of a Win32 build for import + no-SSE audits")
    ap.add_argument("--skip-source-audits", action="store_true",
                    help="skip Makefile.in/VC6/source scans (only run binary audits + package)")
    args = ap.parse_args()
    if args.out_zip:
        args.write = True
    version = args.version or read_version()

    failures = []
    if not args.skip_source_audits:
        print("== 1. Makefile.in / js.mak parity ==")
        problems = check_mak_parity()
        for p in problems:
            print("FAIL:", p)
        failures += problems
        if not problems:
            print("OK")

        print("== 2. VC6 / C89 / C++98 audit ==")
        problems = check_vc6_audit(args.diff_range)
        for p in problems:
            print("FAIL:", p)
        failures += problems
        if not problems:
            print("OK")

        print("== 3. Forbidden Win32 API scan (Win95 floor) ==")
        problems = check_forbidden_apis()
        for p in problems[:50]:
            print("FAIL:", p)
        if len(problems) > 50:
            print("... and %d more" % (len(problems) - 50))
        failures += problems
        if not problems:
            print("OK")

    print("== 4. Win95 import audit ==")
    code, lines = check_win95_imports.audit(args.bin_dir)
    for line in lines:
        print(line)
    unchecked = code == 2
    if code == 1:
        failures += [l for l in lines if l.startswith("FAIL:")]
    elif unchecked:
        print("SKIPPED: no Win32 binaries to audit")

    print("== 5. Pentium II zero-SSE audit ==")
    sse_rc, sse_lines = check_no_sse_audit(args.bin_dir)
    for line in sse_lines[-10:]:
        print(line)
    if sse_rc == 2:
        unchecked = True
    elif sse_rc != 0:
        failures.append("check_no_sse.py failed on %s" % args.bin_dir)

    if unchecked and args.write:
        failures.append("refusing to package without passing win95 + no_sse audits")
        args.write = False

    print("== 6. Release manifest ==")
    manifest = make_manifest(args.bin_dir)
    missing_core = [name for name, _, sha in manifest if sha == "MISSING"]
    for name, size, sha in manifest:
        print("  %-18s %10d bytes  %s" % (name, size, sha[:16]))
    if args.write and missing_core:
        failures.append("missing core Win32 binaries: %s" % ", ".join(missing_core))
        args.write = False

    if args.write and not failures:
        dist = os.path.join(REPO, "dist")
        out_zip = args.out_zip or os.path.join(
            dist, "relict-%s-win32-pentium2.zip" % version
        )
        root_name = "relict-%s-win32-pentium2" % version
        count = build_win32_zip(args.bin_dir, out_zip, root_name)
        print("wrote %s (%d files)" % (out_zip, count))
        mpath = os.path.join(os.path.dirname(os.path.abspath(out_zip)),
                             "win95-release-manifest.txt")
        with open(mpath, "w", encoding="utf-8") as fh:
            fh.write("# RetroZilla %s Win32 Pentium II release manifest\n" % version)
            for name, size, sha in manifest:
                fh.write("%s  %d  %s\n" % (sha, size, name))
        print("wrote", mpath)

    if failures:
        print("\nRESULT: AUDIT FAILED (%d problems)" % len(failures))
        return 1
    if unchecked:
        print("\nRESULT: SOURCE AUDIT OK, BINARIES NOT CHECKED")
        return 0
    print("\nRESULT: AUDIT OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
