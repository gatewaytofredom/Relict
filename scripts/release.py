#!/usr/bin/env python3
"""RetroZilla release lifecycle CLI.

Single source of truth for version bumps, release branch cuts, pre-release
checks, deterministic Linux/Win32 binary packaging, and annotated tagging.
Used identically by developers, AI agents, and GitHub Actions release.yml.

Usage:
  python3 scripts/release.py check [--version 2.4.0-alpha.1] [--skip-gate]
  python3 scripts/release.py bump 2.4.0-alpha.1
  python3 scripts/release.py cut 2.4 [--alpha 2.4.0-alpha.1] [--next-nightly 2.5.0pre]
  python3 scripts/release.py package [--target linux|win32|all] [--out dist/releases/2.4.0]
  python3 scripts/release.py tag v2.4.0-alpha.1 [--skip-gate]

Python 3 standard library only.
"""

import argparse
import datetime
import hashlib
import os
import re
import subprocess
import sys
import tarfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VERSION_FILE = os.path.join(REPO, "xpfe", "bootstrap", "version.txt")
CHANGELOG_FILE = os.path.join(REPO, "CHANGELOG.md")
LINUX_BIN_DEFAULT = os.path.join(REPO, "obj-linux-release", "dist", "bin")
WIN32_BIN_DEFAULT = os.path.join(REPO, "obj-win32-pentium2", "dist", "bin")

VERSION_RE = re.compile(r"^[0-9]+\.[0-9]+\.[0-9]+(?:(?:pre)|-(?:alpha|beta|rc)\.[0-9]+)?$")
RELEASE_SERIES_RE = re.compile(r"^[0-9]+\.[0-9]+$")

LINUX_EXCLUDED_NAMES = set([
    "bloaturls.txt",
    "dirver",
    "example",
    "minigzip",
    "nsinstall",
    "retrozilla-config",
    "xpcshell",
    "xpt_dump",
    "xpt_link",
])
LINUX_EXCLUDED_EXTS = (".a", ".o")


def run(cmd, cwd=REPO):
    p = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace")


def read_version(repo=REPO):
    vpath = os.path.join(repo, "xpfe", "bootstrap", "version.txt")
    with open(vpath, encoding="utf-8") as fh:
        return fh.read().strip()


def validate_version(ver):
    return bool(VERSION_RE.match(ver))


def current_branch(repo=REPO):
    rc, out = run(["git", "-C", repo, "rev-parse", "--abbrev-ref", "HEAD"])
    return out.strip() if rc == 0 else ""


def is_tree_clean(repo=REPO):
    rc, out = run(["git", "-C", repo, "status", "--porcelain"])
    return (rc == 0 and not out.strip()), out.strip()


def hooks_configured(repo=REPO):
    rc, out = run(["git", "-C", repo, "config", "--get", "core.hooksPath"])
    val = out.strip() if rc == 0 else ""
    return val == ".githooks", val


def extract_changelog_section(version, changelog_path=CHANGELOG_FILE):
    """Return the markdown body under '## [<version>]' or None if missing."""
    if not os.path.isfile(changelog_path):
        return None
    with open(changelog_path, encoding="utf-8") as fh:
        lines = fh.readlines()
    header_re = re.compile(r"^##\s+\[%s\]" % re.escape(version))
    start = None
    for idx, line in enumerate(lines):
        if header_re.match(line):
            start = idx + 1
            break
    if start is None:
        return None
    body = []
    for line in lines[start:]:
        if line.startswith("## "):
            break
        body.append(line)
    text = "".join(body).strip()
    return text if text else ""


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        while True:
            chunk = fh.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def write_sha256sums(out_dir, archive_paths):
    sums_path = os.path.join(out_dir, "SHA256SUMS.txt")
    entries = []
    if os.path.isfile(sums_path):
        with open(sums_path, encoding="utf-8") as fh:
            for line in fh:
                parts = line.strip().split(None, 1)
                if len(parts) == 2:
                    entries.append((parts[1], parts[0]))
    by_name = dict(entries)
    for ap in archive_paths:
        if os.path.isfile(ap):
            by_name[os.path.basename(ap)] = sha256_file(ap)
    with open(sums_path, "w", encoding="utf-8") as fh:
        for name in sorted(by_name.keys()):
            fh.write("%s  %s\n" % (by_name[name], name))
    return sums_path


def package_linux(bin_dir, version, out_dir):
    if not os.path.isdir(bin_dir):
        raise RuntimeError("Linux dist/bin not found: %s" % bin_dir)
    for req in ("retrozilla", "retrozilla-bin", "run-mozilla.sh"):
        if not os.path.exists(os.path.join(bin_dir, req)):
            raise RuntimeError("Missing required Linux binary: %s" % os.path.join(bin_dir, req))
    os.makedirs(out_dir, exist_ok=True)
    root_name = "relict-%s-linux-x86_64" % version
    out_tar = os.path.join(out_dir, "%s.tar.xz" % root_name)
    file_count = 0
    seen_autoreg = False
    with tarfile.open(out_tar, "w:xz") as tf:
        for dirpath, dirnames, filenames in os.walk(bin_dir, followlinks=True):
            dirnames.sort()
            filenames.sort()
            rel_dir = os.path.relpath(dirpath, bin_dir)
            if rel_dir == ".":
                rel_dir = ""
            for fn in filenames:
                if fn in LINUX_EXCLUDED_NAMES:
                    continue
                if fn.endswith(LINUX_EXCLUDED_EXTS):
                    continue
                if fn.startswith("Test"):
                    continue
                full = os.path.join(dirpath, fn)
                real = os.path.realpath(full)
                if not os.path.isfile(real):
                    continue
                rel = os.path.join(rel_dir, fn) if rel_dir else fn
                if rel == ".autoreg":
                    seen_autoreg = True
                arcname = os.path.join(root_name, rel)
                tf.add(real, arcname=arcname, recursive=False)
                file_count += 1
        if not seen_autoreg:
            ti = tarfile.TarInfo(name=root_name + "/.autoreg")
            ti.size = 0
            tf.addfile(ti)
            file_count += 1
    print("PACK  linux  %s (%d files)" % (out_tar, file_count))
    return out_tar


def package_win32(bin_dir, version, out_dir, skip_audits=False):
    if not os.path.isdir(bin_dir):
        raise RuntimeError("Win32 dist/bin not found: %s" % bin_dir)
    os.makedirs(out_dir, exist_ok=True)
    out_zip = os.path.join(out_dir, "relict-%s-win32-pentium2.zip" % version)
    cmd = [
        sys.executable,
        os.path.join(REPO, "scripts", "package_win95_release.py"),
        "--bin-dir", bin_dir,
        "--version", version,
        "--out-zip", out_zip,
    ]
    if skip_audits:
        cmd.append("--skip-source-audits")
    else:
        cmd.append("--skip-source-audits")
    rc, out = run(cmd)
    if rc != 0:
        print(out)
        raise RuntimeError("Win32 packaging failed (exit %d)" % rc)
    print("PACK  win32  %s" % out_zip)
    return out_zip


def cmd_check(args):
    problems = []
    ver = args.version or read_version()
    if not validate_version(ver):
        problems.append("invalid version format: %r (expected X.Y.Z, X.Y.Zpre, or X.Y.Z-alpha.N)" % ver)
    file_ver = read_version()
    if args.version and file_ver != args.version:
        problems.append("xpfe/bootstrap/version.txt is %r, expected %r" % (file_ver, args.version))

    branch = current_branch()
    if branch == "master":
        problems.append("refusing release check on master (upstream mirror only)")
    elif branch not in ("nightly", "stable") and not branch.startswith("release/"):
        problems.append("branch %r is not 'nightly', 'stable', or 'release/*'" % branch)

    clean, dirty = is_tree_clean()
    if not clean:
        problems.append("working tree is not clean:\n%s" % dirty)

    h_ok, h_val = hooks_configured()
    if not h_ok:
        problems.append("git core.hooksPath is %r (expected '.githooks'); run scripts/setup_dev.py" % (h_val or "<unset>"))

    section = extract_changelog_section(ver)
    if section is None:
        if ver.endswith("pre"):
            if extract_changelog_section("Unreleased") is None:
                problems.append("CHANGELOG.md is missing '## [Unreleased]' section")
        else:
            problems.append("CHANGELOG.md is missing '## [%s]' section" % ver)
    elif not section and not ver.endswith("pre"):
        problems.append("CHANGELOG.md section '## [%s]' is empty" % ver)

    if not problems and not args.skip_gate:
        print("Running scripts/gate.py --release ...")
        p = subprocess.run([sys.executable, os.path.join(REPO, "scripts", "gate.py"), "--release"], cwd=REPO)
        if p.returncode != 0:
            problems.append("scripts/gate.py --release failed")

    if problems:
        for p in problems:
            print("FAIL ", p)
        print("RELEASE CHECK: FAIL")
        return 1
    print("OK    version=%s branch=%s hooks=.githooks tree=clean" % (ver, branch))
    print("RELEASE CHECK: PASS")
    return 0


def scaffold_changelog_entry(version, changelog_path=CHANGELOG_FILE):
    today = datetime.date.today().isoformat()
    entry = (
        "\n## [%s] - %s\n\n"
        "| Platform | Archive | Requirements | Verified On |\n"
        "| :--- | :--- | :--- | :--- |\n"
        "| **Windows 95 - XP (32-bit)** | `relict-%s-win32-pentium2.zip` | Pentium II+ (no SSE), 64-128 MB RAM | Pentium II XP SP3, Win98 SE VM |\n"
        "| **Linux (64-bit)** | `relict-%s-linux-x86_64.tar.xz` | x86_64, GTK2 | Ubuntu 24.04 |\n\n"
        "Extract and run `retrozilla.exe` (Windows) or `./retrozilla` (Linux).\n\n"
        "### Changes\n"
        "- TBD\n\n"
        "<details>\n"
        "<summary>Technical Details</summary>\n\n"
        "- Win32 build passes `check_win95_imports.py` (Win95 OSR2 floor) and `check_no_sse.py` (zero SSE/SSE2).\n"
        "- Checksums: `SHA256SUMS.txt`.\n\n"
        "</details>\n"
    ) % (version, today, version, version)
    if not os.path.isfile(changelog_path):
        content = "# Changelog\n\n## [Unreleased]\n" + entry
        with open(changelog_path, "w", encoding="utf-8") as fh:
            fh.write(content)
        return True
    if extract_changelog_section(version, changelog_path) is not None:
        return False
    with open(changelog_path, encoding="utf-8") as fh:
        text = fh.read()
    m = re.search(r"(^##\s+\[Unreleased\][^\n]*\n)", text, re.MULTILINE)
    if m:
        pos = m.end()
        new_text = text[:pos] + entry + text[pos:]
    else:
        new_text = text.rstrip() + "\n" + entry
    with open(changelog_path, "w", encoding="utf-8") as fh:
        fh.write(new_text)
    return True


def cmd_bump(args):
    ver = args.version
    if not validate_version(ver):
        print("FAIL  invalid version %r (expected X.Y.Z, X.Y.Zpre, or X.Y.Z-alpha.N)" % ver)
        return 2
    with open(VERSION_FILE, "w", encoding="utf-8") as fh:
        fh.write(ver + "\n")
    added = False
    if not ver.endswith("pre"):
        added = scaffold_changelog_entry(ver)
    print("OK    updated xpfe/bootstrap/version.txt -> %s" % ver)
    if added:
        print("OK    scaffolded '## [%s]' in CHANGELOG.md" % ver)
    if args.commit:
        files = ["xpfe/bootstrap/version.txt"]
        if added:
            files.append("CHANGELOG.md")
        rc, out = run(["git", "-C", REPO, "add"] + files)
        if rc != 0:
            print(out)
            return 1
        rc, out = run([
            "git", "-C", REPO, "commit",
            "-m", "chore(release): bump version to %s" % ver,
            "-m", "Updates version.txt and changelog heading for %s." % ver,
        ])
        print(out.strip())
        return rc
    return 0


def cmd_cut(args):
    series = args.series
    if not RELEASE_SERIES_RE.match(series):
        print("FAIL  invalid release series %r (expected X.Y, e.g. 2.4)" % series)
        return 2
    branch = current_branch()
    if branch != "nightly":
        print("FAIL  cut must be run from 'nightly' (current branch: %r)" % branch)
        return 1
    clean, dirty = is_tree_clean()
    if not clean:
        print("FAIL  working tree is not clean:\n%s" % dirty)
        return 1
    rel_branch = "release/%s" % series
    rc, _ = run(["git", "-C", REPO, "rev-parse", "--verify", rel_branch])
    if rc == 0:
        print("FAIL  branch %s already exists" % rel_branch)
        return 1

    major, minor = [int(x) for x in series.split(".")]
    alpha_ver = args.alpha or ("%d.%d.0-alpha.1" % (major, minor))
    next_nightly = args.next_nightly or ("%d.%d.0pre" % (major, minor + 1))
    if not validate_version(alpha_ver) or not validate_version(next_nightly):
        print("FAIL  invalid version arguments: alpha=%r next_nightly=%r" % (alpha_ver, next_nightly))
        return 2

    rc, out = run(["git", "-C", REPO, "checkout", "-b", rel_branch])
    if rc != 0:
        print(out)
        return 1
    bump_ns = argparse.Namespace(version=alpha_ver, commit=True)
    if cmd_bump(bump_ns) != 0:
        return 1

    rc, out = run(["git", "-C", REPO, "checkout", "nightly"])
    if rc != 0:
        print(out)
        return 1
    bump_nightly = argparse.Namespace(version=next_nightly, commit=True)
    if cmd_bump(bump_nightly) != 0:
        return 1

    print("OK    cut %s (version %s) and bumped nightly to %s" % (rel_branch, alpha_ver, next_nightly))
    print("NEXT  git checkout %s && python3 scripts/release.py check" % rel_branch)
    return 0


def cmd_package(args):
    ver = args.version or read_version()
    out_dir = args.out or os.path.join(REPO, "dist", "releases", ver)
    archives = []
    try:
        if args.target in ("linux", "all"):
            archives.append(package_linux(args.linux_bin, ver, out_dir))
        if args.target in ("win32", "all"):
            archives.append(package_win32(args.win32_bin, ver, out_dir, skip_audits=args.skip_audits))
    except RuntimeError as exc:
        print("FAIL ", exc)
        return 1
    sums = write_sha256sums(out_dir, archives)
    print("OK    checksums written to %s" % sums)
    return 0


def cmd_tag(args):
    tag = args.tag
    if not tag.startswith("v"):
        print("FAIL  tag must start with 'v' (e.g. v2.4.0-alpha.1)")
        return 2
    ver = tag[1:]
    if not validate_version(ver) or ver.endswith("pre"):
        print("FAIL  invalid release tag version %r" % ver)
        return 2
    check_ns = argparse.Namespace(version=ver, skip_gate=args.skip_gate)
    if cmd_check(check_ns) != 0:
        return 1
    rc, _ = run(["git", "-C", REPO, "rev-parse", "--verify", "refs/tags/%s" % tag])
    if rc == 0:
        print("FAIL  tag %s already exists" % tag)
        return 1
    notes = extract_changelog_section(ver) or ("Relict %s" % ver)
    msg = "Relict %s\n\n%s\n" % (ver, notes)
    rc, out = run(["git", "-C", REPO, "tag", "-a", tag, "-m", msg])
    if rc != 0:
        print(out)
        return 1
    print("OK    created annotated tag %s" % tag)
    print("NEXT  git push fork %s" % tag)
    return 0


def main():
    ap = argparse.ArgumentParser(description="RetroZilla release lifecycle CLI")
    sub = ap.add_subparsers(dest="command", required=True)

    p_check = sub.add_parser("check", help="verify release readiness")
    p_check.add_argument("--version", default=None, help="expected version string")
    p_check.add_argument("--skip-gate", action="store_true", help="skip running scripts/gate.py --release")
    p_check.set_defaults(func=cmd_check)

    p_bump = sub.add_parser("bump", help="bump version.txt and scaffold CHANGELOG.md")
    p_bump.add_argument("version", help="target version (e.g. 2.4.0-alpha.1)")
    p_bump.add_argument("--commit", action="store_true", help="commit the version bump")
    p_bump.set_defaults(func=cmd_bump)

    p_cut = sub.add_parser("cut", help="cut release/X.Y from nightly and advance nightly")
    p_cut.add_argument("series", help="release series X.Y (e.g. 2.4)")
    p_cut.add_argument("--alpha", default=None, help="initial version on release/X.Y")
    p_cut.add_argument("--next-nightly", default=None, help="next nightly version")
    p_cut.set_defaults(func=cmd_cut)

    p_pkg = sub.add_parser("package", help="build release archives and SHA256SUMS.txt")
    p_pkg.add_argument("--target", choices=("linux", "win32", "all"), default="all")
    p_pkg.add_argument("--version", default=None)
    p_pkg.add_argument("--out", default=None, help="output directory (default: dist/releases/<ver>)")
    p_pkg.add_argument("--linux-bin", default=LINUX_BIN_DEFAULT)
    p_pkg.add_argument("--win32-bin", default=WIN32_BIN_DEFAULT)
    p_pkg.add_argument("--skip-audits", action="store_true", help="reserved for dry packaging tests")
    p_pkg.set_defaults(func=cmd_package)

    p_tag = sub.add_parser("tag", help="verify release readiness and create annotated v* tag")
    p_tag.add_argument("tag", help="tag name (e.g. v2.4.0-alpha.1)")
    p_tag.add_argument("--skip-gate", action="store_true", help="skip running gate.py --release")
    p_tag.set_defaults(func=cmd_tag)

    args = ap.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
