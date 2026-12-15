"""Run all layers for a scope and turn raw diagnostics into gated findings."""

from __future__ import annotations

import os
import re
import time
from concurrent.futures import ThreadPoolExecutor

from . import compdb, layer_compiler, layer_cppcheck, layer_patterns, layer_tidy, tools
from .model import SEV_RANK, Finding, apply_suppressions, compute_priority, run_bounded
from .scope import classify, git


class Options:
    def __init__(self, **kw):
        self.jobs = kw.get("jobs", 4)
        self.timeout = kw.get("timeout", 900)
        self.mem_mb = kw.get("mem_mb", 6144)
        self.layers = kw.get("layers", "ABCD")
        self.fail_on = kw.get("fail_on", "high")
        self.out = kw["out"]
        self.header_tus = kw.get("header_tus", 2)


def _built_somewhere(path: str, trees: dict) -> bool:
    obj = os.path.splitext(os.path.basename(path))[0] + ".o"
    return any(os.path.isfile(os.path.join(t.path, os.path.dirname(path), obj)) for t in trees.values())


def context_tus(repo: str, headers: list, have: set, cfg: dict, limit: int, trees: dict) -> list:
    """TUs that include changed headers, so B/C see header-only changes.

    Only TUs that a configured objdir really builds are eligible: other includers
    (GTK1/Mac/Qt widget backends, unbuilt tests) cannot be compiled on this host.
    """
    if limit <= 0:
        return []
    extra = []
    for h in headers:
        base = os.path.basename(h)
        rc, out, _ = git(repo, "grep", "-l", "-F", '#include "%s"' % base, "--", "*.c", "*.cpp")
        if rc != 0:
            continue
        cands = [p for p in out.splitlines() if p not in have and p not in extra
                 and not p.startswith(cfg["canary_dir"]) and _built_somewhere(p, trees)]
        same = os.path.dirname(h).split("/")[0]
        cands.sort(key=lambda p: (p.split("/")[0] != same, len(p)))
        extra.extend(cands[:limit])
    return extra


def parse_verify(tus: list, clang, jobs: int, timeout: int, mem_mb: int, log) -> dict:
    """Layer A check: every TU must parse under clang without errors."""
    if not clang:
        return {"status": "NOT RUN", "detail": "clang not found; compile database not parse-verified"}
    t0 = time.time()

    def one(tu):
        a = compdb.clang_args(tu)
        a[0] = clang.path
        rc, out, st = run_bounded(a + ["-fsyntax-only", "-w", "-ferror-limit=3", tu.source],
                                  cwd=tu.directory, timeout=timeout, mem_mb=mem_mb)
        errs = [l for l in out.splitlines() if "error:" in l][:3]
        if st != "ok":
            errs.append("%s after %ss" % (st, timeout))
        elif rc != 0 and not errs:
            errs.append("clang exit %d" % rc)
        return tu, errs

    failures = {}
    with ThreadPoolExecutor(max_workers=jobs) as ex:
        for tu, errs in ex.map(one, tus):
            if errs:
                failures[tu.path] = errs
                log("  A parse failure: %s (%s)" % (tu.path, errs[0][:160]))
    return {"status": "DEGRADED" if failures else "PASS", "parsed": len(tus) - len(failures),
            "failures": failures, "seconds": round(time.time() - t0, 1)}


def run(repo: str, cfg: dict, scope, opts: Options, log, canary=None) -> dict:
    """Run the pipeline. `canary` = (platform, {"c": dir, "cxx": dir}) for --canary."""
    t_all = time.time()
    os.makedirs(opts.out, exist_ok=True)
    ex = compdb.Extractor(repo, cfg, opts.out, opts.jobs)
    mapper = compdb.make_mapper(repo, ex)
    layers = {}

    tu_paths = scope.tus(cfg)
    ctx = []
    if canary:
        plat, tdirs = canary
        tus, gaps = {}, {}
        for p in tu_paths:
            tu = ex.template_for(p, plat, tdirs["c" if p.endswith(".c") else "cxx"])
            if tu:
                tu.note = "canary: flags of %s/%s" % (plat, tdirs["c" if p.endswith(".c") else "cxx"])
                tus[p] = tu
            else:
                gaps[p] = "no %s objdir to borrow canary flags from" % plat
        ex.via = {}
    else:
        ctx = context_tus(repo, scope.headers(cfg), set(tu_paths), cfg, opts.header_tus, ex.trees)
        tus, gaps = ex.extract(tu_paths + ctx) if ex.trees else ({}, {p: "no configured objdir" for p in tu_paths})
    tu_list = sorted(tus.values(), key=lambda t: t.path)
    compdb_dirs = compdb.write_compdb(opts.out, tus, gaps, getattr(ex, "via", {}))
    known_gap = {p: w for p, w in gaps.items() if ex.unbuildable_reason(p)}
    bad_gap = {p: w for p, w in gaps.items() if p not in known_gap and p not in ctx}
    fidelity = {}
    for t in tu_list:
        fidelity[t.fidelity] = fidelity.get(t.fidelity, 0) + 1

    clang = tools.find_clang()
    findings = []
    if "A" in opts.layers:
        pv = parse_verify(tu_list, clang, opts.jobs, opts.timeout, opts.mem_mb, log)
        status = pv["status"]
        if bad_gap and status != "NOT RUN":
            status = "DEGRADED"
        layers["A"] = dict(pv, status=status, tus=len(tu_list), objdirs={k: v.path for k, v in ex.trees.items()},
                           fidelity=fidelity, gaps_unbuildable=known_gap, gaps_unexpected=bad_gap,
                           context_tus=ctx, included_via=getattr(ex, "via", {}),
                           compile_commands=compdb_dirs)
        log("Layer A: %d TUs (%s), parse %s, %d documented gaps, %d unexpected gaps"
            % (len(tu_list), fidelity, pv["status"], len(known_gap), len(bad_gap)))

    if "B" in opts.layers:
        if not tu_list:
            layers["B"] = {"status": "NOT RUN", "detail": "no TUs with compile commands"}
        else:
            f, st = layer_compiler.run_layer(tu_list, mapper, opts.jobs, opts.timeout, opts.mem_mb, log)
            findings += f
            layers["B"] = st
        log("Layer B: %s" % layers["B"]["status"])

    if "C" in opts.layers:
        tidy = tools.find_clang_tidy()
        f, st = layer_tidy.run_layer(tu_list, compdb_dirs, tidy, clang, mapper, opts.jobs,
                                     opts.timeout, opts.mem_mb, log) if tu_list else \
            ([], {"status": "NOT RUN", "detail": "no TUs"})
        findings += f
        layers["C-clang"] = st
        log("Layer C (clang): %s" % st["status"])
        cc = tools.find_cppcheck()
        cfg_file = os.path.join(repo, "scripts", "data", "static_audit", "gecko.cfg")
        f, st = layer_cppcheck.run_layer(tu_list, cc, cfg_file, mapper, opts.jobs, opts.timeout,
                                         opts.mem_mb, log) if tu_list else \
            ([], {"status": "NOT RUN", "detail": "no TUs"})
        findings += f
        layers["C-cppcheck"] = st
        log("Layer C (cppcheck): %s" % st["status"])

    if "D" in opts.layers:
        f, st = layer_patterns.run_layer(repo, sorted(scope.files), lambda p: classify(p, cfg), log)
        findings += f
        layers["D"] = st
        log("Layer D: %s (%d files)" % (st["status"], len(scope.files)))

    kept, dropped = postprocess(repo, cfg, scope, findings, opts.fail_on)
    gating = [f for f in kept if f.gating]
    degraded = [k for k, v in layers.items() if v["status"] == "DEGRADED"]
    not_run = [k for k, v in layers.items() if v["status"] == "NOT RUN"]
    verdict = "FAIL" if gating or degraded else "PASS"
    return {
        "verdict": verdict, "gating": len(gating), "degraded": degraded, "not_run": not_run,
        "layers": layers, "findings": kept, "dropped_out_of_scope": dropped,
        "seconds": round(time.time() - t_all, 1),
    }


IDIOM_ROOT = re.compile(r"\bJS_PUSH_(?:SINGLE_)?TEMP_ROOT\w*\s*\(")


def _rooting_idiom(findings: list, read_text) -> None:
    """cppcheck autoVariables on JS_PUSH_TEMP_ROOT lines describes SpiderMonkey's rooting
    idiom itself (a stack slot linked into cx), not a bug. The hazard it can hide, a
    return before JS_POP_TEMP_ROOT, is checked precisely by relict-js-root-leak, so these
    are kept but downgraded to low with that reason recorded."""
    cache = {}
    for f in findings:
        if f.tool != "cppcheck" or f.rule != "autoVariables":
            continue
        lines = cache.get(f.path)
        if lines is None:
            lines = cache[f.path] = read_text(f.path).splitlines()
        if 0 < f.line <= len(lines) and IDIOM_ROOT.search(lines[f.line - 1]):
            f.severity = "low"
            f.extra["downgraded"] = "JS_PUSH_TEMP_ROOT idiom; return paths checked by relict-js-root-leak"


EXACT_NOLINT = re.compile(r"\bNOLINT(?:NEXTLINE)?\(\s*[A-Za-z][\w.-]*\s*\)")


def _vendored_exact_nolint(findings: list, read_text) -> None:
    """A NOLINT that names one exact check and ships verbatim in a vendored third-party
    library (origin "vendored") is not a fork-added blanket suppression. It is still
    reported, because clang-tidy honors it, but downgraded to low. Bare NOLINT, and
    any NOLINT in fork-written code, stays high."""
    for f in findings:
        if f.rule != "relict-suppression-blanket" or f.origin != "vendored":
            continue
        lines = read_text(f.path).splitlines()
        if 0 < f.line <= len(lines) and EXACT_NOLINT.search(lines[f.line - 1]):
            f.severity = "low"
            f.extra["downgraded"] = "exact-check NOLINT in vendored upstream code"


def postprocess(repo: str, cfg: dict, scope, findings: list, fail_on: str) -> tuple:
    def read_text(path):
        try:
            with open(os.path.join(repo, path), encoding="utf-8", errors="replace") as fp:
                return fp.read()
        except OSError:
            return ""

    seen = set()
    kept = []
    dropped = 0
    for f in findings:
        if not scope.has_file(f.path):
            dropped += 1
            continue
        k = f.key()
        if k in seen:
            continue
        seen.add(k)
        f.tier, f.origin = classify(f.path, cfg)
        f.in_scope = scope.in_scope(f.path, f.line)
        kept.append(f)
    _rooting_idiom(kept, read_text)
    _vendored_exact_nolint(kept, read_text)
    problems = apply_suppressions(kept, read_text)
    for p in problems:
        if scope.has_file(p.path):
            p.tier, p.origin = classify(p.path, cfg)
            p.in_scope = scope.in_scope(p.path, p.line)
            kept.append(p)
    threshold = SEV_RANK[fail_on]
    for f in kept:
        f.priority = compute_priority(f)
        f.gating = f.in_scope and not f.suppressed and SEV_RANK.get(f.severity, 0) >= threshold
    kept.sort(key=lambda f: (f.priority, -SEV_RANK.get(f.severity, 0), f.path, f.line, f.tool))
    return kept, dropped
