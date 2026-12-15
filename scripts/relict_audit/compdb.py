"""Layer A: an accurate compile database captured from the real build system.

Commands come from write-free `make` dry runs in the configured objdirs:
  make -n -k -o Makefile MDDEPDIR=.relict-no-deps -C <objdir>/<dir> -W <topsrcdir>/<dir>/foo.cpp foo.o
GNU make still runs the recipes that remake included makefiles under -n, so:
never pass -B (it forces config/myconfig.mk and myrules.mk to be re-touched);
use -W <source> so only the wanted object is out of date; `-o Makefile` stops
the Makefile: Makefile.in regeneration rule; and the MDDEPDIR override stops
the .deps/.all.pp rewrite. Verified write-free over whole objdirs. NSS is built by coreconf, which is dry-run with
`-W <source>` and the DEFAULT_GMAKE_FLAGS of the objdir's security/manager.

Paths are rewritten from the objdir's topsrcdir to the analyzed tree, and when
those differ (a git worktree) the exported dist/ headers, which are symlinks into
topsrcdir, are mirrored into a shadow tree that points at the analyzed sources.
"""

from __future__ import annotations

import json
import os
import re
import shlex
import shutil
import threading
from concurrent.futures import ThreadPoolExecutor
from dataclasses import asdict, dataclass

from .model import run_bounded
from .scope import git

C_EXTS = (".c",)
PATH_FLAGS = ("-I", "-include", "-isystem", "-iquote", "-idirafter", "-imacros")
DROP_FLAGS = {"-pipe", "-mno-cygwin", "-c"}
DROP_PREFIXES = ("-Wp,-MD", "-Wp,-MMD", "-MD", "-MMD", "-MF", "-MT", "-MQ")


@dataclass
class TU:
    path: str           # repo-relative source
    platform: str       # linux or win32
    directory: str      # working directory for the command
    args: list          # compiler argv: compiler first, no -c/-o/source
    source: str         # absolute source path in the analyzed tree
    fidelity: str       # make-dryrun, coreconf-dryrun, dir-template, synthesized
    note: str = ""

    @property
    def is_c(self) -> bool:
        return self.path.endswith(C_EXTS)


class ObjTree:
    def __init__(self, path: str, platform: str):
        self.path = os.path.abspath(path)
        self.platform = platform
        self.topsrcdir = self._read_topsrcdir()

    def _read_topsrcdir(self) -> str:
        try:
            with open(os.path.join(self.path, "Makefile"), encoding="utf-8", errors="replace") as fp:
                for line in fp:
                    m = re.match(r"^topsrcdir\s*=\s*(\S+)", line)
                    if m:
                        return os.path.abspath(m.group(1))
        except OSError:
            pass
        return ""

    def has_makefile(self, rel_dir: str) -> bool:
        return os.path.isfile(os.path.join(self.path, rel_dir, "Makefile"))


def main_worktree(repo: str) -> str:
    rc, out, _ = git(repo, "rev-parse", "--path-format=absolute", "--git-common-dir")
    if rc == 0 and out.strip():
        return os.path.dirname(out.strip())
    return repo


def find_objtrees(repo: str) -> dict:
    """Locate configured objdirs: env override, this tree, then the main worktree."""
    import glob
    found = {}
    names = {"linux": ("RELICT_OBJDIR_LINUX", ["obj-linux-release"], "obj-linux-*"),
             "win32": ("RELICT_OBJDIR_WIN32",
                       ["obj-win32-pentium2", "obj-win32-i586-mmx", "obj-win32-i586", "obj-win32-release"],
                       "obj-win32-*")}
    for plat, (env, cands, pattern) in names.items():
        paths = [os.environ[env]] if os.environ.get(env) else []
        for root in (repo, main_worktree(repo)):
            paths.extend(os.path.join(root, c) for c in cands)
            for match in sorted(glob.glob(os.path.join(root, pattern))):
                if match not in paths and os.path.isdir(match):
                    paths.append(match)
        for p in paths:
            tree = ObjTree(p, plat)
            if os.path.isfile(os.path.join(p, "Makefile")) and tree.topsrcdir:
                found[plat] = tree
                break
    return found


# --------------------------------------------------------------------------- rewriting

class Rewriter:
    """Map paths from an objdir's topsrcdir onto the analyzed tree."""

    def __init__(self, repo: str, tree: ObjTree, shadow_root: str):
        self.repo = os.path.abspath(repo)
        self.tree = tree
        self.same = os.path.realpath(tree.topsrcdir) == os.path.realpath(self.repo)
        self.shadow = os.path.join(shadow_root, tree.platform)
        self.dist = os.path.join(tree.path, "dist")
        self._mirrored = set()
        self._lock = threading.Lock()

    def path(self, p: str, cwd: str) -> str:
        p = os.path.normpath(os.path.join(cwd, p))
        if self.same:
            return p
        if p == self.dist or p.startswith(self.dist + os.sep):
            return self._shadow_dir(p)
        if p.startswith(self.tree.path + os.sep):
            return p
        top = self.tree.topsrcdir
        if p.startswith(top + os.sep):
            return os.path.join(self.repo, os.path.relpath(p, top))
        return p

    def _shadow_dir(self, p: str) -> str:
        rel = os.path.relpath(p, self.tree.path)
        dst = os.path.join(self.shadow, rel)
        if os.path.isdir(p):
            with self._lock:
                if p not in self._mirrored:
                    self._mirror(p, dst)
                    self._mirrored.add(p)
        elif os.path.isfile(p):
            return self._retarget(p)
        return dst

    def _retarget(self, p: str) -> str:
        real = os.path.realpath(p)
        top = os.path.realpath(self.tree.topsrcdir) + os.sep
        objp = os.path.realpath(self.tree.path) + os.sep
        if real.startswith(top) and not real.startswith(objp):
            cand = os.path.join(self.repo, real[len(top):])
            if os.path.exists(cand):
                return cand
        return real

    def _mirror(self, src: str, dst: str) -> None:
        for dirpath, dirnames, filenames in os.walk(src, followlinks=False):
            rel = os.path.relpath(dirpath, src)
            out = os.path.normpath(os.path.join(dst, rel))
            os.makedirs(out, exist_ok=True)
            for name in filenames + [d for d in dirnames if os.path.islink(os.path.join(dirpath, d))]:
                link = os.path.join(out, name)
                if not os.path.lexists(link):
                    os.symlink(self._retarget(os.path.join(dirpath, name)), link)


def normalize_args(tokens: list, cwd: str, rw: Rewriter) -> tuple:
    """Return (argv without -c/-o/source/dep flags, source path) with rewritten paths."""
    args, source, i = [], None, 0
    while i < len(tokens):
        t = tokens[i]
        if t == "ccache" and i == 0:
            i += 1
            continue
        if t == "-o":
            i += 2
            continue
        if t in DROP_FLAGS or t.startswith(DROP_PREFIXES):
            i += 2 if t in ("-MF", "-MT", "-MQ") else 1
            continue
        if t in PATH_FLAGS and i + 1 < len(tokens):
            args.extend([t, rw.path(tokens[i + 1], cwd)])
            i += 2
            continue
        matched = False
        for fl in ("-I", "-isystem", "-iquote", "-idirafter"):
            if t.startswith(fl) and len(t) > len(fl) and not t.startswith("-include"):
                args.append(fl + rw.path(t[len(fl):], cwd))
                matched = True
                break
        if matched:
            i += 1
            continue
        if not t.startswith("-") and t.endswith((".c", ".cc", ".cpp", ".cxx")) and i > 0:
            source = rw.path(t, cwd)
            i += 1
            continue
        args.append(t)
        i += 1
    return args, source


def _compile_lines(output: str):
    for line in output.splitlines():
        if " -c " not in line and not line.rstrip().endswith(" -c"):
            continue
        try:
            yield shlex.split(line)
        except ValueError:
            continue


def _real_compiler(argv0: str, platform: str) -> str:
    base = os.path.basename(argv0)
    if platform == "win32" and base.startswith("i686-w64-mingw32"):
        here = os.path.dirname(os.path.abspath(argv0))
        for d in os.environ.get("PATH", "").split(os.pathsep):
            cand = os.path.join(d, base)
            if os.path.abspath(d) != here and os.access(cand, os.X_OK):
                return cand
        return shutil.which(base) or base
    return argv0


def _rel(repo: str, p: str) -> str:
    rp = os.path.relpath(os.path.realpath(p), os.path.realpath(repo))
    return rp


# --------------------------------------------------------------------------- extraction

class Extractor:
    def __init__(self, repo: str, cfg: dict, out_dir: str, jobs: int = 4):
        self.repo = os.path.abspath(repo)
        self.cfg = cfg
        self.trees = find_objtrees(self.repo)
        self.jobs = jobs
        shadow = os.path.join(out_dir, "shadow-dist")
        self.rw = {p: Rewriter(self.repo, t, shadow) for p, t in self.trees.items()}
        self._nss_flags = None
        self._pvars = {}
        self.force_platform = {}

    def platform_order(self, path: str) -> list:
        """Forced platform, else a tree that really built the object, else by path markers."""
        if path in self.force_platform:
            return [p for p in [self.force_platform[path]] if p in self.trees]
        win_first = any(m in path for m in self.cfg["win32_markers"])
        order = ["win32", "linux"] if win_first else ["linux", "win32"]
        obj = os.path.splitext(os.path.basename(path))[0] + ".o"
        built = [p for p in order if p in self.trees and
                 os.path.isfile(os.path.join(self.trees[p].path, os.path.dirname(path), obj))]
        return built + [p for p in order if p in self.trees and p not in built]

    def _mozilla_dir(self, plat: str, rel_dir: str, paths: list, bare: bool = False) -> dict:
        tree = self.trees[plat]
        objd = os.path.join(tree.path, rel_dir)
        targets = sorted({os.path.splitext(os.path.basename(p))[0] + ".o" for p in paths})
        whatif = []
        for p in sorted(paths):
            # -W must name the VPATH-resolved path; a bare basename makes make treat
            # the file as present in the objdir and the source token loses its path.
            # Sources that are also explicit targets (jsopcode.c: jsopcode.tbl) are
            # keyed by bare name, so a second round retries with bare=True.
            whatif += ["-W", os.path.basename(p) if bare else os.path.join(tree.topsrcdir, p)]
        pv = self.parent_vars(plat, paths[0]) if paths else []
        cmd = ["make", "-n", "-k", "--no-print-directory", "-o", "Makefile",
               "MDDEPDIR=.relict-no-deps", "-C", objd] + pv + whatif + targets
        rc, out, status = run_bounded(cmd, timeout=180)
        got = {}
        for toks in _compile_lines(out):
            args, src = normalize_args(toks, objd, self.rw[plat])
            if not src:
                continue
            if bare and src.startswith(objd + os.sep) and not os.path.exists(src):
                # bare -W name: resolve through the directory's VPATH (its srcdir)
                src = self.rw[plat].path(os.path.join(tree.topsrcdir, rel_dir,
                                                      os.path.relpath(src, objd)), objd)
            rel = _rel(self.repo, src)
            if rel in paths and rel not in got:
                args[0] = _real_compiler(args[0], plat)
                got[rel] = TU(rel, plat, objd, args, src, "make-dryrun")
        return got

    def _candidate_dirs(self, path: str, plat: str) -> list:
        d = os.path.dirname(path)
        out = []
        for _ in range(4):
            if not d:
                break
            if self.trees[plat].has_makefile(d):
                out.append(d)
            d = os.path.dirname(d)
        return out

    def make_var(self, plat: str, rel_dir: str, var: str) -> str | None:
        """Expanded value of a make variable in an objdir directory (write-free)."""
        tree = self.trees.get(plat)
        if not tree or not tree.has_makefile(rel_dir):
            return None
        cmd = ["make", "-s", "-n", "--no-print-directory", "-o", "Makefile", "MDDEPDIR=.relict-no-deps",
               "-C", os.path.join(tree.path, rel_dir),
               "--eval", "rzprint: ; @echo RZVAL $(%s)" % var, "rzprint"]
        rc, out, _ = run_bounded(cmd, timeout=120)
        for line in out.splitlines():
            if "RZVAL" in line:
                return line.split("RZVAL", 1)[1].strip()
        return None

    def parent_vars(self, plat: str, path: str) -> list:
        """VAR=value overrides a parent Makefile passes to this TU's sub-make."""
        out = []
        for prefix, spec in self.cfg.get("parent_vars", {}).items():
            if prefix.startswith("_") or not path.startswith(prefix):
                continue
            for var in spec["vars"]:
                key = (plat, spec["from"], var)
                if key not in self._pvars:
                    self._pvars[key] = self.make_var(plat, spec["from"], var)
                if self._pvars[key] is not None:
                    out.append("%s=%s" % (var, self._pvars[key]))
        return out

    # NSS (coreconf) -------------------------------------------------------
    def nss_flags(self) -> list:
        if self._nss_flags is not None:
            return self._nss_flags
        val = self.make_var("linux", "security/manager", "DEFAULT_GMAKE_FLAGS")
        toks = shlex.split(val) if val else []
        self._nss_flags = [t for t in toks if "=" in t and not t.startswith(("MAKE=", "-"))]
        return self._nss_flags

    def _nss(self, path: str) -> TU | None:
        flags = self.nss_flags()
        if not flags:
            return None
        base = os.path.basename(path)
        d = os.path.dirname(path)
        while d.startswith("security/nss/"):
            srcd = os.path.join(self.repo, d)
            if os.path.isfile(os.path.join(srcd, "Makefile")):
                rel_src = os.path.relpath(os.path.join(self.repo, path), srcd)
                cmd = ["make", "-n", "-k", "--no-print-directory", "-C", srcd] + flags + ["-W", rel_src]
                rc, out, _ = run_bounded(cmd, timeout=300)
                for toks in _compile_lines(out):
                    if any(t == rel_src or t.endswith("/" + base) or t == base for t in toks):
                        same = Rewriter(self.repo, self.trees["linux"], "")
                        same.same = True
                        args, src = normalize_args(toks, srcd, same)
                        if src and _rel(self.repo, src) == path:
                            return TU(path, "linux", srcd, args, src, "coreconf-dryrun")
            d = os.path.dirname(d)
        return None

    # fallbacks ------------------------------------------------------------
    def _template(self, path: str) -> TU | None:
        for prefix, tpl in self.cfg["templates"].items():
            if prefix.startswith("_") or not path.startswith(prefix):
                continue
            plat = tpl["platform"]
            is_c = path.endswith(C_EXTS)
            tdir = tpl.get("lang_dirs", {}).get("c" if is_c else "cxx", tpl["dir"])
            return self.template_for(path, plat, tdir)
        return None

    def template_for(self, path: str, plat: str, tdir: str) -> TU | None:
        """Compile `path` with the flags of a real objdir directory plus its own dir."""
        if plat not in self.trees:
            return None
        is_c = path.endswith(C_EXTS)
        objd = os.path.join(self.trees[plat].path, tdir)
        try:
            # host_* objects are build tools compiled by the host compiler
            objs = sorted(f for f in os.listdir(objd)
                          if f.endswith(".o") and not f.startswith("host_"))[:12]
        except OSError:
            return None
        # -W only sources that exist: a what-if on a missing foo.c would make the
        # C pattern rule win for a C++ object.
        whatif = []
        srcd = os.path.join(self.trees[plat].topsrcdir, tdir)
        for o in objs:
            for ext in (".cpp", ".c", ".cc"):
                cand = os.path.join(srcd, o[:-2] + ext)
                if os.path.isfile(cand):
                    whatif += ["-W", cand]
                    break
        cmd = ["make", "-n", "-k", "--no-print-directory", "-o", "Makefile",
               "MDDEPDIR=.relict-no-deps", "-C", objd] + whatif + objs
        rc, out, _ = run_bounded(cmd, timeout=180)
        for toks in _compile_lines(out):
            args, src = normalize_args(toks, objd, self.rw[plat])
            if src and src.endswith(C_EXTS) == is_c:
                args[0] = _real_compiler(args[0], plat)
                srcdir = os.path.join(self.repo, os.path.dirname(path))
                args = [args[0], "-I" + srcdir] + args[1:]
                return TU(path, plat, objd, args, os.path.join(self.repo, path), "dir-template",
                          "flags borrowed from %s/%s" % (plat, tdir))
        return None

    def _synth(self, path: str) -> TU | None:
        spec = self.cfg.get("synthesized", {}).get(path)
        if not spec:
            return None
        srcd = os.path.join(self.repo, os.path.dirname(path))
        args = list(spec["args"])
        args[0] = shutil.which(args[0]) or args[0]
        return TU(path, spec["platform"], srcd, args, os.path.join(self.repo, path), "synthesized",
                  "exact command from config synthesized[]")

    def unbuildable_reason(self, path: str) -> str:
        for prefix, why in self.cfg.get("unbuildable", {}).items():
            if not prefix.startswith("_") and path.startswith(prefix):
                return why
        return ""

    # driver ---------------------------------------------------------------
    def extract(self, paths: list) -> tuple:
        """Return (tus, gaps) where gaps maps path -> reason it has no compile command."""
        tus, gaps = {}, {}
        pending = []
        self.via = {}
        inc = {k: v for k, v in self.cfg.get("included_sources", {}).items() if not k.startswith("_")}
        paths = list(paths)
        for p in list(paths):
            if p in inc:
                via = inc[p]["via"]
                self.via[p] = via
                self.force_platform[via] = inc[p]["platform"]
                paths.remove(p)
                if via not in paths:
                    paths.append(via)
        for p in paths:
            why = self.unbuildable_reason(p)
            if why:
                gaps[p] = why
                continue
            s = self._synth(p)
            if s:
                tus[p] = s
            else:
                pending.append(p)

        nss = [p for p in pending if p.startswith("security/nss/")]
        moz = [p for p in pending if not p.startswith("security/nss/")]

        # Each TU has an ordered list of (platform, objdir dir) candidates: preferred
        # platform first, nearest directory first. Round k tries every TU's k-th
        # candidate, grouped so each directory costs one make invocation.
        cands = {p: [(plat, d) for plat in self.platform_order(p)
                     for d in self._candidate_dirs(p, plat)] for p in moz}
        remaining = list(moz)
        for attempt in range(max([len(c) for c in cands.values()] + [0])):
            groups = {}
            for p in remaining:
                if attempt < len(cands[p]):
                    groups.setdefault(cands[p][attempt], []).append(p)
            if not groups:
                break
            with ThreadPoolExecutor(max_workers=self.jobs) as ex:
                results = list(ex.map(lambda kv: self._mozilla_dir(kv[0][0], kv[0][1], kv[1]),
                                      groups.items()))
            for got in results:
                tus.update(got)
            remaining = [p for p in remaining if p not in tus]
            if not remaining:
                break

        # Bare-name retry in each TU's nearest directory (see _mozilla_dir).
        groups = {}
        for p in remaining:
            if cands.get(p):
                groups.setdefault(cands[p][0], []).append(p)
        for (plat, d), ps in groups.items():
            tus.update(self._mozilla_dir(plat, d, ps, bare=True))
        remaining = [p for p in remaining if p not in tus]

        self.nss_flags()  # compute once before threads use it

        with ThreadPoolExecutor(max_workers=self.jobs) as ex:
            for p, tu in zip(nss, ex.map(self._nss, nss)):
                if tu:
                    tus[p] = tu
                else:
                    remaining.append(p)

        for p in remaining:
            tu = self._template(p)
            if tu:
                tus[p] = tu
            elif p not in tus:
                gaps[p] = "no compile command: no objdir Makefile builds it and no template applies"
        return tus, gaps


# --------------------------------------------------------------------------- output

CLANG_DROP = {"-fno-lifetime-dse", "-mno-cygwin", "-fno-tree-vrp", "-fconserve-space",
              "-fno-schedule-insns2", "-ffunction-sections", "-fdata-sections"}


# Pre-C99 constructs GCC 13 accepts as warnings but clang 16+ rejects by default.
# These only restore GCC's dialect; diagnostics stay visible to every layer.
CLANG_C_DIALECT = ["-Wno-error=incompatible-function-pointer-types", "-Wno-error=int-conversion",
                   "-Wno-error=implicit-function-declaration", "-Wno-error=incompatible-pointer-types",
                   "-Wno-error=implicit-int", "-Wno-error=return-type"]


def clang_args(tu: TU) -> list:
    """Adapt a GCC argv to clang (compiler swap, target triple, GCC-only flags removed).

    config/gcc_hidden.h only does `#pragma GCC visibility push(hidden)`; clang rejects
    the resulting visibility mismatches that GCC tolerates, and symbol visibility
    has no effect on analysis, so that forced include is dropped.
    """
    out = ["clang" if tu.is_c else "clang++"]
    if tu.platform == "win32":
        out.append("--target=i686-w64-mingw32")
    if tu.is_c:
        out.extend(CLANG_C_DIALECT)
    args = tu.args[1:]
    i = 0
    while i < len(args):
        a = args[i]
        if a == "-include" and i + 1 < len(args) and args[i + 1].endswith("gcc_hidden.h"):
            i += 2
            continue
        if not (a in CLANG_DROP or a.startswith(("-Werror", "-mtune="))):
            out.append(a)
        i += 1
    return out


def write_compdb(out_dir: str, tus: dict, gaps: dict, via: dict = None) -> dict:
    """Write per-platform GCC and clang compile_commands.json plus metadata."""
    os.makedirs(out_dir, exist_ok=True)
    paths = {}
    for flavor in ("gcc", "clang"):
        for plat in sorted({t.platform for t in tus.values()}):
            d = os.path.join(out_dir, "compdb", flavor, plat)
            os.makedirs(d, exist_ok=True)
            entries = []
            for tu in sorted(tus.values(), key=lambda t: t.path):
                if tu.platform != plat:
                    continue
                argv = tu.args if flavor == "gcc" else clang_args(tu)
                entries.append({"directory": tu.directory, "file": tu.source,
                                "arguments": argv + ["-c", tu.source, "-o", "/dev/null"]})
            with open(os.path.join(d, "compile_commands.json"), "w", encoding="utf-8") as fp:
                json.dump(entries, fp, indent=1)
            paths["%s/%s" % (flavor, plat)] = d
    with open(os.path.join(out_dir, "compdb", "meta.json"), "w", encoding="utf-8") as fp:
        json.dump({"tus": {p: asdict(t) for p, t in sorted(tus.items())}, "gaps": gaps,
                   "included_via": via or {}}, fp, indent=1)
    return paths


class PathMapper:
    """Map a diagnostic path (shadow header, objdir symlink, main checkout) to a repo path."""

    def __init__(self, repo: str, extra_roots: list):
        self.repo = os.path.realpath(repo)
        self.roots = [os.path.realpath(r) for r in extra_roots if r]
        self._cache = {}

    def __call__(self, path: str, cwd: str = "") -> str:
        key = (path, cwd)
        if key in self._cache:
            return self._cache[key]
        p = os.path.realpath(os.path.join(cwd, path)) if cwd else os.path.realpath(path)
        out = p
        for root in [self.repo] + self.roots:
            if p.startswith(root + os.sep):
                rel = p[len(root) + 1:]
                if not rel.startswith("obj-"):
                    out = rel
                    break
        self._cache[key] = out
        return out

    def mapper_roots(self) -> list:
        return [self.repo] + self.roots


def make_mapper(repo: str, ex: "Extractor") -> PathMapper:
    return PathMapper(repo, [t.topsrcdir for t in ex.trees.values()])
