#!/usr/bin/env python3
"""RetroZilla single verification gate (kanban cards 116 and 187).

Runs every gate stage and prints one line per stage:
    PASS     stage ran and succeeded
    FAIL     stage ran and failed (blocks the card; prints 40-line tail + full log path)
    NOT RUN  stage could not run here (missing or stale Win32 tree); NEVER a pass

Usage:
  python3 scripts/gate.py                 # all stages, no card checks
  python3 scripts/gate.py --card 099      # also verify the card file: no unchecked
                                          # acceptance boxes, no known_fail entries
                                          # pointing at the card
  python3 scripts/gate.py --stage build   # run one stage only
  python3 scripts/gate.py --fast          # incremental subdir build + targeted tests
                                          # (developer iteration only; NOT a merge gate)
  python3 scripts/gate.py --static        # also run the opt-in static security audit
  python3 scripts/gate.py --stage static  # run only the static security audit

Stages:
  vc6       scripts/check_vc6_compat.py --diff-range nightly..HEAD
  build     MOZCONFIG=mozconfig-linux.txt make -f client.mk build (Linux GCC)
  tests     scripts/run_modern_tests.py (rzTests js+browser, htm assertions)
  reftests  fast reftest subset via scripts/run_reftests.py --fast
  win95     scripts/check_win95_imports.py on a fresh Win32 tree
  no_sse    scripts/check_no_sse.py on a fresh Win32 tree
  static    (opt-in normally; mandatory under --release) scripts/static_audit.py
            --base nightly: diff-scoped compiler, clang-tidy/CSA, cppcheck and
            RCE pattern checks; needs a configured objdir and optional analyzers,
            so normal runs skip it unless --static is passed, while --release
            runs it automatically and hard-fails on NOT RUN or findings

Exit code: 0 only if no stage is FAIL and (with --card) the card is clean.
Python 3 standard library only.
"""

import argparse
import glob
import json
import os
import re
import subprocess
import sys
import tempfile
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RZTESTS = os.environ.get("RZ_RZTESTS_DIR") or os.path.join(REPO, "rzTests")
EXPECTED_JSON = os.path.join(RZTESTS, "expected-results.json")


def resolve_kanban_dir():
    """Locate the personal kanban board, which lives outside the repository.

    Order: $RZ_KANBAN_DIR, then `git config retrozilla.kanbandir` (stored in the
    shared .git/config, so every worktree sees it), then a legacy in-repo kanban/
    directory for old checkouts. Returns None when no board is configured.
    """
    env = os.environ.get("RZ_KANBAN_DIR")
    if env:
        return env
    try:
        proc = subprocess.Popen(
            ["git", "-C", REPO, "config", "--get", "retrozilla.kanbandir"],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        )
        out = proc.communicate()[0].decode("utf-8", "replace").strip()
        if proc.returncode == 0 and out:
            return os.path.expanduser(out)
    except OSError:
        pass
    legacy = os.path.join(REPO, "kanban")
    return legacy if os.path.isdir(legacy) else None


KANBAN = resolve_kanban_dir()
FAILURE_TAIL_LINES = 40

NATIVE_EXTS = (".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".tbl", ".idl")

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import card_evidence
from run_modern_tests import load_expected_results


def run(cmd, cwd=REPO, env=None, timeout=3600):
    try:
        p = subprocess.run(cmd, cwd=cwd, env=env, timeout=timeout,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return p.returncode, p.stdout.decode("utf-8", "replace")
    except subprocess.TimeoutExpired as e:
        out = (e.stdout or b"").decode("utf-8", "replace")
        return 124, out + "\n<TIMEOUT>"


def save_and_print_failure(stage_name, output):
    log_path = "/tmp/rz-gate-%s.log" % stage_name
    try:
        with open(log_path, "w", encoding="utf-8") as fp:
            fp.write(output or "")
    except OSError:
        log_path = "(unable to write log)"
    lines = (output or "").splitlines()
    tail = lines[-FAILURE_TAIL_LINES:] if lines else ["(no output)"]
    print("--- tail of %s output (%d/%d lines; full log: %s) ---" % (
        stage_name, len(tail), len(lines), log_path))
    for line in tail:
        print("  %s" % line)
    print("--- end of %s tail ---" % stage_name)


def find_win32_bin_dir():
    env_dir = os.environ.get("RELICT_OBJDIR_WIN32")
    if env_dir:
        p = os.path.join(env_dir, "dist", "bin")
        if os.path.isdir(p):
            return p
    for cand in ("obj-win32-pentium2", "obj-win32-i586-mmx", "obj-win32-i586", "obj-win32-release"):
        p = os.path.join(REPO, cand, "dist", "bin")
        if os.path.isdir(p):
            return p
    return None


def latest_native_source_mtime():
    """Return latest timestamp of native C/C++/build changes in HEAD or working tree."""
    latest = 0.0
    rc, out = run([
        "git", "log", "-1", "--format=%ct", "HEAD", "--",
        "*.c", "*.cc", "*.cpp", "*.h", "*.tbl", "*.idl",
        "*Makefile*", "mozconfig*",
    ])
    if rc == 0 and out.strip().isdigit():
        latest = float(int(out.strip()))

    rc2, out2 = run(["git", "status", "--porcelain"])
    if rc2 == 0:
        for line in out2.splitlines():
            if len(line) < 4:
                continue
            path = line[3:].strip().split(" -> ")[-1]
            if path.endswith(NATIVE_EXTS) or "Makefile" in os.path.basename(path) or path.startswith("mozconfig"):
                full = os.path.join(REPO, path)
                if os.path.isfile(full):
                    try:
                        latest = max(latest, os.path.getmtime(full))
                    except OSError:
                        pass
    return latest


def check_win32_freshness(win32_dir):
    """Return (is_fresh, detail_if_stale) comparing Win32 binaries to native source changes."""
    newest_bin = 0.0
    for sub in ("", "components"):
        for ext in ("*.exe", "*.dll"):
            for path in glob.glob(os.path.join(win32_dir, sub, ext)):
                try:
                    newest_bin = max(newest_bin, os.path.getmtime(path))
                except OSError:
                    pass
    if newest_bin <= 0.0:
        return False, "no .exe/.dll binaries found under %s" % win32_dir

    src_mtime = latest_native_source_mtime()
    if src_mtime > newest_bin + 1.0:
        age_min = (src_mtime - newest_bin) / 60.0
        tree_name = os.path.basename(os.path.dirname(os.path.dirname(win32_dir)))
        return False, "stale Win32 build (%s binaries are %.1fm older than latest native source change)" % (
            tree_name, age_min)
    return True, ""


def changed_files_for_fast():
    files = set()
    for cmd in (
        ["git", "diff", "--name-only", "nightly..HEAD"],
        ["git", "diff", "--name-only"],
        ["git", "diff", "--name-only", "--cached"],
    ):
        rc, out = run(cmd)
        if rc == 0:
            for line in out.splitlines():
                if line.strip():
                    files.add(line.strip())
    return sorted(files)


def infer_fast_subdirs_and_filters(changed_files):
    """Map changed repo paths to (incremental_make_subdirs, rzTests_only_filters, needs_full_tests)."""
    subdirs = []
    filters = []
    needs_layout_link = False
    needs_full_tests = False

    for path in changed_files:
        base = os.path.basename(path)
        if path in ("scripts/run_modern_tests.py", "rzTests/expected-results.json"):
            needs_full_tests = True
        if path.startswith("rzTests/") and path.endswith((".htm", ".html", ".js")):
            stem = os.path.splitext(base)[0]
            if stem not in filters:
                filters.append(stem)

        if path.endswith(NATIVE_EXTS) or base == "Makefile.in":
            parent = os.path.dirname(path)
            if parent.endswith("/shims"):
                parent = os.path.dirname(parent)
            if parent and parent not in subdirs:
                subdirs.append(parent)
            if path.startswith(("layout/", "content/", "dom/", "parser/")):
                needs_layout_link = True

        if path.startswith("js/src/") and "rz-js-" not in filters:
            filters.append("rz-js-")
        elif path.startswith("layout/style/") and "rz-css-" not in filters:
            filters.append("rz-css-")
        elif path.startswith("layout/generic/nsFlex") and "flex" not in filters:
            filters.append("flex")
        elif path.startswith("layout/generic/nsGrid") and "grid" not in filters:
            filters.append("grid")
        elif path.startswith("dom/") and "rz-dom-" not in filters:
            filters.append("rz-dom-")
        elif path.startswith("netwerk/") and "rz-net-" not in filters:
            filters.append("rz-net-")
        elif path.startswith("parser/htmlparser/") and "rz-html" not in filters:
            filters.append("rz-html")

    if needs_layout_link and "layout/build" not in subdirs:
        subdirs.append("layout/build")
    return subdirs, filters, needs_full_tests


def stage_vc6():
    rc, out = run([sys.executable, "scripts/check_vc6_compat.py",
                   "--diff-range", "nightly..HEAD"])
    return rc == 0, "exit=%s" % rc, out


def stage_build():
    env = dict(os.environ, MOZCONFIG=os.path.join(REPO, "mozconfig-linux.txt"))
    rc, out = run(["make", "-f", "client.mk", "build"], env=env, timeout=3600)
    # client.mk dirties .mozconfig.mk; restore it so the tree stays clean
    run(["git", "checkout", "--", ".mozconfig.mk"])
    try:
        os.remove(os.path.join(REPO, ".mozconfig.out"))
    except OSError:
        pass
    return rc == 0, "exit=%s" % rc, out


def stage_build_fast(changed_files):
    subdirs, _, _ = infer_fast_subdirs_and_filters(changed_files)
    if not subdirs:
        return True, "no native sources touched (fast skip)", ""
    objdir = os.path.join(REPO, "obj-linux-release")
    if not os.path.isdir(objdir):
        return stage_build()
    combined = []
    for sub in subdirs:
        target = os.path.join(objdir, sub)
        if not os.path.isdir(target):
            return stage_build()
        rc, out = run(["make", "-C", target], timeout=1800)
        combined.append("=== make -C %s (rc=%d) ===\n%s" % (target, rc, out))
        if rc != 0:
            return False, "exit=%s (subdir %s)" % (rc, sub), "\n".join(combined)
    return True, "incremental subdirs: %s" % ", ".join(subdirs), "\n".join(combined)


def stage_tests(results_json_path=None):
    cmd = [sys.executable, "scripts/run_modern_tests.py"]
    if results_json_path:
        cmd.extend(["--results-json", results_json_path])
    rc, out = run(cmd, timeout=3600)
    return rc == 0, "exit=%s" % rc, out


def stage_tests_fast(changed_files):
    _, filters, needs_full = infer_fast_subdirs_and_filters(changed_files)
    if needs_full:
        return stage_tests()
    if not filters:
        return True, "no browser/JS test filters matched (fast skip; run full gate before merge)", ""
    combined = []
    for flt in filters:
        rc, out = run([sys.executable, "scripts/run_modern_tests.py", "--only", flt], timeout=1800)
        combined.append("=== run_modern_tests.py --only %s (rc=%d) ===\n%s" % (flt, rc, out))
        if rc != 0:
            return False, "exit=%s (--only %s)" % (rc, flt), "\n".join(combined)
    return True, "targeted filters: %s" % ", ".join(filters), "\n".join(combined)


def stage_reftests():
    script = os.path.join(REPO, "scripts", "run_reftests.py")
    if not os.path.isfile(script):
        return None, "scripts/run_reftests.py does not exist yet (card 111)", ""
    rc, out = run([sys.executable, "scripts/run_reftests.py", "--fast"], timeout=1800)
    return rc == 0, "exit=%s" % rc, out


def stage_win95():
    script = os.path.join(REPO, "scripts", "check_win95_imports.py")
    win32 = find_win32_bin_dir()
    if win32 is None:
        return None, "no Win32 build tree (obj-win32-pentium2 or obj-win32-release) on this machine", ""
    fresh, reason = check_win32_freshness(win32)
    if not fresh:
        return None, reason, ""
    rc, out = run([sys.executable, script, win32])
    return rc == 0, "exit=%s (%s)" % (rc, os.path.basename(os.path.dirname(os.path.dirname(win32)))), out


def stage_no_sse():
    script = os.path.join(REPO, "scripts", "check_no_sse.py")
    if not os.path.isfile(script):
        return None, "scripts/check_no_sse.py not found", ""
    win32 = find_win32_bin_dir()
    if win32 is None:
        return None, "no Win32 build tree (obj-win32-pentium2 or obj-win32-release) on this machine", ""
    fresh, reason = check_win32_freshness(win32)
    if not fresh:
        return None, reason, ""
    rc, out = run([sys.executable, script, win32], timeout=600)
    return rc == 0, "exit=%s (%s)" % (rc, os.path.basename(os.path.dirname(os.path.dirname(win32)))), out


def stage_static():
    """Static security audit of changes since nightly (docs/static-audit.md)."""
    out_dir = tempfile.mkdtemp(prefix="relict-gate-static-")
    rc, out = run([sys.executable, "scripts/static_audit.py", "--base", "nightly", "--quiet",
                   "--out", out_dir], timeout=7200)
    not_run = []
    try:
        with open(os.path.join(out_dir, "findings.json"), encoding="utf-8") as fp:
            layers = json.load(fp).get("layers", {})
        not_run = sorted(k for k, v in layers.items() if v.get("status") == "NOT RUN")
    except (OSError, ValueError):
        if rc == 0 and "no C/C++ sources in scope" in out:
            return True, "no C/C++ changes since nightly", out
        return False, "exit=%s (no findings.json in %s)" % (rc, out_dir), out
    if rc == 0 and not_run:
        return None, "analyzers not installed (layers NOT RUN: %s)" % ", ".join(not_run), out
    detail = "exit=%s (report: %s)" % (rc, out_dir)
    if not_run:
        detail += " [layers NOT RUN: %s]" % ", ".join(not_run)
    return rc == 0, detail, out


STAGES = [
    ("vc6", stage_vc6),
    ("build", stage_build),
    ("tests", stage_tests),
    ("reftests", stage_reftests),
    ("win95", stage_win95),
    ("no_sse", stage_no_sse),
]


def check_card(card_id, stage_results=None, results_json_path=None):
    """Verify card acceptance boxes, linked evidence (card 240), proof runs (card 241),
    and known_fail.
    Returns (clean, problems, warnings, manual_boxes, proof_info)."""
    problems = []
    warnings = []
    manual_boxes = []
    proof_info = {"exempt_reason": None, "results": {}}
    card_file = None
    if KANBAN is None:
        problems.append(
            "kanban board not configured: set RZ_KANBAN_DIR or run "
            "`git config retrozilla.kanbandir <path-to-board>` (the board is not in the repo)"
        )
    for lane in ("02-in-progress", "03-review"):
        if KANBAN is None:
            break
        d = os.path.join(KANBAN, lane)
        if not os.path.isdir(d):
            continue
        for f in os.listdir(d):
            if f.startswith(card_id + "-"):
                card_file = os.path.join(d, f)
    if card_file is None:
        if KANBAN is not None:
            problems.append("card file %s-* not found in 02-in-progress/ or 03-review/ of %s" % (card_id, KANBAN))
    else:
        with open(card_file, encoding="utf-8") as fh:
            text = fh.read()
        results_data = None
        if results_json_path and os.path.isfile(results_json_path):
            try:
                with open(results_json_path, encoding="utf-8") as rfh:
                    results_data = json.load(rfh)
            except (OSError, ValueError) as exc:
                problems.append("failed to read test results JSON %s: %s" % (results_json_path, exc))
        ev = card_evidence.verify_card_evidence(
            text,
            card_id=card_id,
            stage_results=stage_results,
            results_data=results_data,
            repo_root=REPO,
            rztests_dir=RZTESTS,
        )
        problems.extend(ev["problems"])
        warnings.extend(ev["warnings"])
        manual_boxes.extend(ev["manual_boxes"])
        proof_info["exempt_reason"] = ev.get("proof_exempt_reason")
        proof_info["results"] = ev.get("proof_results", {})
    if os.path.isfile(EXPECTED_JSON):
        try:
            known = load_expected_results(RZTESTS).get("known_fail", {})
        except ValueError as e:
            problems.append("expectations error: %s" % e)
            known = {}
        listed = [name for name, card in known.items() if str(card) == str(card_id)]
        if listed:
            problems.append("known_fail still lists: %s" % ", ".join(sorted(listed)))
    return not problems, problems, warnings, manual_boxes, proof_info


def check_hooks_path():
    p = subprocess.run(
        ["git", "-C", REPO, "config", "--get", "core.hooksPath"],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
    )
    val = p.stdout.decode("utf-8", "replace").strip() if p.returncode == 0 else ""
    return val == ".githooks", val


def check_clean_tree():
    p = subprocess.run(
        ["git", "-C", REPO, "status", "--porcelain"],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
    )
    out = p.stdout.decode("utf-8", "replace").strip()
    return (p.returncode == 0 and not out), out


def main():
    ap = argparse.ArgumentParser(description="RetroZilla single gate (cards 116 & 187)")
    ap.add_argument("--card", help="card id (e.g. 099) to check for done-readiness")
    ap.add_argument("--stage", help="run only this stage")
    ap.add_argument("--fast", action="store_true",
                    help="incremental subdir build + targeted tests (NOT a merge gate)")
    ap.add_argument("--release", action="store_true",
                    help="strict release gate: require clean tree, .githooks, and zero NOT RUN stages")
    ap.add_argument("--static", action="store_true",
                    help="also run the opt-in static security audit stage (scripts/static_audit.py)")
    args = ap.parse_args()

    if args.fast and args.card:
        print("ERROR: --fast is for inner-loop iteration only and cannot be combined with --card")
        return 2
    if args.release and (args.fast or args.stage):
        print("ERROR: --release cannot be combined with --fast or --stage")
        return 2

    hooks_ok, hooks_val = check_hooks_path()
    if not hooks_ok:
        msg = "git core.hooksPath is %r (expected '.githooks'); run 'python3 scripts/setup_dev.py'" % (
            hooks_val or "<unset>",
        )
        if args.release:
            print("FAIL     hooks     %s" % msg)
            print("GATE: FAIL (release mode requires .githooks configured)")
            return 1
        print("WARN     hooks     %s" % msg)

    if args.release:
        clean_ok, dirty_out = check_clean_tree()
        if not clean_ok:
            print("FAIL     git-tree  working tree is not clean (commit or stash changes first)")
            for line in dirty_out.splitlines()[:10]:
                print("  %s" % line)
            print("GATE: FAIL (release mode requires a clean working tree)")
            return 1
        print("PASS     git-tree  working tree clean")

    with tempfile.TemporaryDirectory(prefix="rz-gate-") as gate_tmp:
        results_json_path = os.path.join(gate_tmp, "results.json") if args.card else None

        if args.fast:
            print("=== FAST MODE (incremental subdir build + targeted tests; NOT a merge gate) ===")
            changed = changed_files_for_fast()
            fast_stages = [
                ("vc6", stage_vc6),
                ("build", lambda: stage_build_fast(changed)),
                ("tests", lambda: stage_tests_fast(changed)),
            ]
            if args.static or args.stage == "static":
                fast_stages.append(("static", stage_static))
            stages = fast_stages if not args.stage else [s for s in fast_stages if s[0] == args.stage]
        else:
            full_stages = [
                (name, (lambda: stage_tests(results_json_path=results_json_path)) if name == "tests" else fn)
                for name, fn in STAGES
            ]
            if args.static or args.release or args.stage == "static":
                full_stages.append(("static", stage_static))
            stages = full_stages if not args.stage else [s for s in full_stages if s[0] == args.stage]

        if args.stage and not stages:
            print("unknown stage: %s" % args.stage)
            return 2

        failed = False
        stage_results = {}
        t_all = time.time()
        for name, fn in stages:
            t0 = time.time()
            ok, detail, out = fn()
            dt = time.time() - t0
            if ok is None:
                stage_results[name] = "NOT RUN"
                if args.release:
                    print("FAIL     %-9s %s [NOT RUN is a hard fail in --release] (%.1fs)" % (name, detail, dt))
                    failed = True
                else:
                    print("NOT RUN  %-9s %s (%.1fs)" % (name, detail, dt))
            elif ok:
                stage_results[name] = "PASS"
                print("PASS     %-9s %s (%.1fs)" % (name, detail, dt))
            else:
                stage_results[name] = "FAIL"
                print("FAIL     %-9s %s (%.1fs)" % (name, detail, dt))
                save_and_print_failure(name, out)
                failed = True

        if args.card:
            clean, problems, warnings, manual_boxes, proof_info = check_card(
                args.card,
                stage_results=stage_results,
                results_json_path=results_json_path,
            )
            for w in warnings:
                print("WARN     card %-4s %s" % (args.card, w))
            if proof_info["exempt_reason"]:
                print("PROOF    card %-4s exempt: PROOF: none (%s)" % (
                    args.card, proof_info["exempt_reason"]
                ))
            for tname, pentry in sorted(proof_info["results"].items()):
                if pentry.get("status") == "PASS":
                    print("PROOF    card %-4s PASS %s (%s)" % (
                        args.card, tname, pentry.get("detail", "")
                    ))
            if manual_boxes:
                print("MANUAL   card %-4s %d manual box(es) (not automated):" % (args.card, len(manual_boxes)))
                for mb in manual_boxes:
                    print("  - %s (manual: %s)" % (mb["text"], mb["reason"]))
            if clean:
                print("PASS     card %-4s acceptance boxes verified, no known_fail entries" % args.card)
            else:
                for p in problems:
                    print("FAIL     card %-4s %s" % (args.card, p))
                failed = True

        if args.fast:
            suffix = "FAST MODE - NOT MERGE GATE"
        elif args.release:
            suffix = "PASS (release gate)"
        else:
            suffix = "PASS (NOT RUN stages are not passes)"
        print("GATE: %s (total %.1fs)" % ("FAIL" if failed else suffix, time.time() - t_all))
        return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
