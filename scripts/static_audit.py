#!/usr/bin/env python3
"""RetroZilla diff-scoped static security audit (docs/static-audit.md).

Layers:
  A  compile database captured from write-free make dry runs (+ clang parse check)
  B  compiler security diagnostics with each TU's exact flags (GCC / MinGW GCC)
  C  clang-tidy + Clang Static Analyzer, and cppcheck with a Gecko allocator library
  D  deterministic RCE pattern rules (stdlib only, parser-resilient)

Usage:
  python3 scripts/static_audit.py                      # changes vs nightly, changed lines gate
  python3 scripts/static_audit.py --base upstream      # everything this fork added or modified
  python3 scripts/static_audit.py --base upstream --scope files   # whole fork-touched files
  python3 scripts/static_audit.py --paths netwerk/protocol/http/src parser/htmlparser
  python3 scripts/static_audit.py --canary             # prove every layer fires on planted bugs
  python3 scripts/static_audit.py --install-help       # how to get clang-tidy / cppcheck

Exit status: 0 PASS, 1 FAIL (a gating finding, or any layer with parse/tool
failures), 2 usage error, 3 with --require-all-layers when a layer is NOT RUN.
Python 3 standard library only; analyzers are optional and never needed to build.
"""

from __future__ import annotations

import argparse
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from relict_audit import canary, pipeline, report, tools  # noqa: E402
from relict_audit.model import SEVERITIES, install_signal_cleanup, write_json, write_sarif  # noqa: E402
from relict_audit.scope import build_scope, git, load_config  # noqa: E402

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def parse_args(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("--base", default="nightly",
                    help="'nightly' (default), 'upstream' (origin/master merge-base), or any git ref")
    ap.add_argument("--scope", choices=("lines", "files"), default="lines",
                    help="gate on changed lines (default) or on whole changed files")
    ap.add_argument("--paths", nargs="+", metavar="PATH",
                    help="audit every source file under these paths (all lines in scope)")
    ap.add_argument("--canary", action="store_true", help="run the planted-bug self test")
    ap.add_argument("--canary-platforms", default="linux,win32",
                    help="objdir platforms for --canary (default linux,win32; missing trees are skipped)")
    ap.add_argument("--layers", default="ABCD", help="subset of layers to run, e.g. BD")
    ap.add_argument("--fail-on", choices=SEVERITIES[1:], default="high",
                    help="minimum severity of an in-scope finding that fails the run (default high)")
    ap.add_argument("--jobs", type=int, default=4, help="parallel analyzer processes (default 4)")
    ap.add_argument("--timeout", type=int, default=900, help="seconds per TU per tool (default 900)")
    ap.add_argument("--mem-mb", type=int, default=6144, help="address-space cap per analyzer process")
    ap.add_argument("--header-tus", type=int, default=2,
                    help="extra TUs analyzed per changed header (default 2)")
    ap.add_argument("--out", help="output directory (default /tmp/relict-static-audit-<time>)")
    ap.add_argument("--require-all-layers", action="store_true",
                    help="exit 3 when any layer is NOT RUN (release-style strictness)")
    ap.add_argument("--quiet", action="store_true", help="only print the summary")
    ap.add_argument("--install-help", action="store_true", help="print how to install optional tools")
    return ap.parse_args(argv)


def main(argv=None) -> int:
    args = parse_args(argv)
    install_signal_cleanup()
    if args.install_help:
        print(tools.INSTALL_HELP)
        return 0
    bad = set(args.layers) - set("ABCD")
    if bad:
        print("unknown layer(s): %s" % "".join(sorted(bad)))
        return 2
    cfg = load_config(REPO)
    out = os.path.abspath(args.out or "/tmp/relict-static-audit-%s" % time.strftime("%Y%m%d-%H%M%S"))
    os.makedirs(out, exist_ok=True)
    opts = pipeline.Options(jobs=args.jobs, timeout=args.timeout, mem_mb=args.mem_mb,
                            layers=args.layers, fail_on=args.fail_on, out=out,
                            header_tus=args.header_tus)
    log = (lambda m: None) if args.quiet else (lambda m: print(m, flush=True))
    head = git(REPO, "rev-parse", "HEAD")[1].strip()

    if args.canary:
        plats = [p.strip() for p in args.canary_platforms.split(",") if p.strip()]
        from relict_audit.compdb import find_objtrees
        have = find_objtrees(REPO)
        skipped = [p for p in plats if p not in have]
        plats = [p for p in plats if p in have]
        if not plats:
            print("NOT RUN  canary: no configured objdir (obj-linux-* / obj-win32-*)")
            return 3 if args.require_all_layers else 1
        ok, lines, results = canary.run(REPO, cfg, opts, log, plats)
        text = "\n".join(lines) + "\n"
        for plat, (res, pok, _, _) in results.items():
            meta = {"mode": "canary/%s" % plat, "repo": REPO, "head": head, "scope_desc": "canary",
                    "files": 0, "tus": res["layers"].get("A", {}).get("tus", 0), "scope_mode": "all",
                    "fail_on": args.fail_on}
            text += "\n" + report.summary_text(meta, res, limit=80)
            write_json(os.path.join(out, plat, "findings.json"), meta, res["layers"], res["findings"])
            write_sarif(os.path.join(out, plat, "findings.sarif"), dict(meta), res["findings"])
        if skipped:
            text += "\nNOT RUN  canary platform(s) without an objdir: %s\n" % ", ".join(skipped)
        text += "\nCANARY: %s (outputs: %s)\n" % ("PASS" if ok else "FAIL", out)
        with open(os.path.join(out, "canary.txt"), "w", encoding="utf-8") as fp:
            fp.write(text)
        print(text, end="")
        if not ok:
            return 1
        return 3 if (skipped and args.require_all_layers) else 0

    scope = build_scope(REPO, cfg, args.base, args.scope, args.paths or [])
    log("scope: %s, %d files (%d TUs)" % (scope.base_desc, len(scope.files), len(scope.tus(cfg))))
    if not scope.files:
        print("PASS: no C/C++ sources in scope (%s)" % scope.base_desc)
        return 0
    res = pipeline.run(REPO, cfg, scope, opts, log)
    meta = {"mode": "paths" if args.paths else "diff", "repo": REPO, "head": head,
            "scope_desc": scope.base_desc, "base_sha": scope.base_sha, "scope_mode": scope.mode,
            "files": len(scope.files), "tus": len(scope.tus(cfg)), "fail_on": args.fail_on,
            "layers_requested": args.layers, "verdict": res["verdict"]}
    write_json(os.path.join(out, "findings.json"), meta, res["layers"], res["findings"])
    write_sarif(os.path.join(out, "findings.sarif"), meta, res["findings"])
    with open(os.path.join(out, "triage.md"), "w", encoding="utf-8") as fp:
        fp.write(report.triage_markdown(meta, res))
    text = report.summary_text(meta, res)
    text += "outputs: %s/{summary.txt,triage.md,findings.json,findings.sarif,compdb/}\n" % out
    with open(os.path.join(out, "summary.txt"), "w", encoding="utf-8") as fp:
        fp.write(text)
    print(text, end="")
    if res["verdict"] == "FAIL":
        return 1
    if res["not_run"] and args.require_all_layers:
        return 3
    return 0


if __name__ == "__main__":
    sys.exit(main())
