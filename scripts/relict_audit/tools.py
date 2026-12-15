"""Locate optional analyzers. A missing tool makes its layer NOT RUN, never PASS.

Search order: explicit env var, PATH, then the user-local prefix that
docs/static-audit.md describes ($RELICT_STATIC_TOOLS_DIR, default
~/.local/opt/relict-static-tools, populated from Ubuntu packages without root).
"""

from __future__ import annotations

import glob
import os
import re
import shutil
import subprocess


def tools_prefix() -> str:
    return os.environ.get("RELICT_STATIC_TOOLS_DIR") or os.path.expanduser("~/.local/opt/relict-static-tools")


def _version(cmd: list, env=None) -> str:
    try:
        p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, timeout=30)
        return p.stdout.decode("utf-8", "replace").strip().splitlines()[0] if p.returncode == 0 else ""
    except (OSError, subprocess.TimeoutExpired, IndexError):
        return ""


def _first(cands: list) -> str:
    for c in cands:
        if not c:
            continue
        p = c if os.path.isabs(c) else shutil.which(c)
        if p and os.access(p, os.X_OK):
            return p
    return ""


class Tool:
    def __init__(self, name: str, path: str, version: str = "", env: dict = None, extra: dict = None):
        self.name, self.path, self.version = name, path, version
        self.env = env
        self.extra = extra or {}

    def __bool__(self) -> bool:
        return bool(self.path)


def find_clang_tidy() -> Tool:
    pre = tools_prefix()
    cands = [os.environ.get("RELICT_CLANG_TIDY"), "clang-tidy"] + ["clang-tidy-%d" % v for v in range(21, 13, -1)]
    cands += sorted(glob.glob(os.path.join(pre, "usr/lib/llvm-*/bin/clang-tidy")), reverse=True)
    path = _first(cands)
    if not path:
        return Tool("clang-tidy", "")
    try:
        full = subprocess.run([path, "--version"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              timeout=30).stdout.decode("utf-8", "replace")
    except (OSError, subprocess.TimeoutExpired):
        return Tool("clang-tidy", "")
    m = re.search(r"version (\d+)\.\d+\.\d+", full)
    if not m:
        return Tool("clang-tidy", "")
    major = m.group(1)
    # A clang-tidy unpacked outside its LLVM tree cannot find its builtin headers
    # (stddef.h, stdarg.h); point it at the matching clang's resource directory.
    resource = ""
    for cand in ("/usr/lib/llvm-%s/lib/clang/%s" % (major, major),
                 os.path.join(os.path.dirname(os.path.dirname(path)), "lib", "clang", major)):
        if major and os.path.isfile(os.path.join(cand, "include", "stddef.h")):
            resource = cand
            break
    return Tool("clang-tidy", path, "clang-tidy %s" % m.group(0),
                extra={"major": major, "resource_dir": resource})


def find_clang() -> Tool:
    path = _first([os.environ.get("RELICT_CLANG"), "clang"] + ["clang-%d" % v for v in range(21, 13, -1)])
    return Tool("clang", path, _version([path, "--version"]) if path else "")


def find_cppcheck() -> Tool:
    pre = tools_prefix()
    path = _first([os.environ.get("RELICT_CPPCHECK"), "cppcheck", os.path.join(pre, "usr/bin/cppcheck")])
    if not path:
        return Tool("cppcheck", "")
    env = None
    if path.startswith(pre):
        env = dict(os.environ)
        libdir = os.path.join(pre, "usr/lib/x86_64-linux-gnu")
        env["LD_LIBRARY_PATH"] = libdir + (os.pathsep + env["LD_LIBRARY_PATH"] if env.get("LD_LIBRARY_PATH") else "")
    ver = _version([path, "--version"], env=env)
    if not ver:
        return Tool("cppcheck", "")
    return Tool("cppcheck", path, ver, env=env)


def find_compilers(tus: list) -> dict:
    """Map each compiler argv[0] used by the compile database to whether it runs."""
    out = {}
    for c in sorted({t.args[0] for t in tus}):
        out[c] = bool(_version([c, "--version"]))
    return out


INSTALL_HELP = """\
Optional analyzers can be installed without root from Ubuntu's signed packages:

  d=$(mktemp -d) && cd "$d" && apt-get download clang-tidy-18 cppcheck libtinyxml2-10
  P=${RELICT_STATIC_TOOLS_DIR:-$HOME/.local/opt/relict-static-tools}; mkdir -p "$P"
  for f in *.deb; do dpkg-deb -x "$f" "$P"; done
  ln -sfn ../lib/x86_64-linux-gnu/cppcheck/cfg "$P/usr/bin/cfg"

clang-tidy-18 needs the libclang-cpp18 and libllvm18 runtime libraries that
the clang-18 package already installs. With root, `apt install clang-tidy cppcheck`
works too. Nothing here is needed to build the browser.
"""
