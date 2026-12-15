#!/usr/bin/env python3
"""Unit tests for scripts/release.py and Win32/Linux packaging helpers."""

import os
import sys
import tarfile
import tempfile
import unittest
import zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "scripts"))

import package_win95_release
import release


class TestReleaseHelpers(unittest.TestCase):
    def test_validate_version(self):
        for good in ("2.4.0", "2.4.0pre", "2.4.0-alpha.1", "2.4.0-beta.2", "2.4.0-rc.1"):
            self.assertTrue(release.validate_version(good), good)
        for bad in ("", "v2.4.0", "2.4", "2.4.0-alpha", "2.4.0-dev.1", "abc"):
            self.assertFalse(release.validate_version(bad), bad)

    def test_changelog_scaffold_and_extract(self):
        with tempfile.TemporaryDirectory() as tmp:
            cl = os.path.join(tmp, "CHANGELOG.md")
            with open(cl, "w", encoding="utf-8") as fh:
                fh.write("# Changelog\n\n## [Unreleased]\n\n- pending item\n")
            self.assertIsNone(release.extract_changelog_section("2.4.0-alpha.1", cl))
            self.assertTrue(release.scaffold_changelog_entry("2.4.0-alpha.1", cl))
            self.assertFalse(release.scaffold_changelog_entry("2.4.0-alpha.1", cl))
            sec = release.extract_changelog_section("2.4.0-alpha.1", cl)
            self.assertIn("Changes", sec)
            self.assertIn("Technical Details", sec)

    def test_package_linux_dereferences_symlinks_and_excludes_tools(self):
        with tempfile.TemporaryDirectory() as tmp:
            src_real = os.path.join(tmp, "real")
            bin_dir = os.path.join(tmp, "dist_bin")
            out_dir = os.path.join(tmp, "out")
            os.makedirs(src_real)
            os.makedirs(bin_dir)

            real_bin = os.path.join(src_real, "retrozilla-bin")
            with open(real_bin, "wb") as fh:
                fh.write(b"ELF-TEST")
            os.symlink(real_bin, os.path.join(bin_dir, "retrozilla-bin"))
            for name in ("retrozilla", "run-mozilla.sh", "xpcshell", "bloaturls.txt"):
                with open(os.path.join(bin_dir, name), "wb") as fh:
                    fh.write(b"x")

            tar_path = release.package_linux(bin_dir, "2.4.0-alpha.1", out_dir)
            sums_path = release.write_sha256sums(out_dir, [tar_path])
            self.assertTrue(os.path.isfile(tar_path))
            self.assertTrue(os.path.isfile(sums_path))

            with tarfile.open(tar_path, "r:xz") as tf:
                names = set(tf.getnames())
                self.assertIn("retrozilla-2.4.0-alpha.1-linux-x86_64/retrozilla-bin", names)
                self.assertIn("retrozilla-2.4.0-alpha.1-linux-x86_64/.autoreg", names)
                self.assertNotIn("retrozilla-2.4.0-alpha.1-linux-x86_64/xpcshell", names)
                self.assertNotIn("retrozilla-2.4.0-alpha.1-linux-x86_64/bloaturls.txt", names)
                member = tf.getmember("retrozilla-2.4.0-alpha.1-linux-x86_64/retrozilla-bin")
                self.assertTrue(member.isfile())

    def test_build_win32_zip_dereferences_symlinks_and_excludes_tools(self):
        with tempfile.TemporaryDirectory() as tmp:
            src_real = os.path.join(tmp, "real")
            bin_dir = os.path.join(tmp, "dist_bin")
            out_zip = os.path.join(tmp, "out", "retrozilla-2.4.0-win32-pentium2.zip")
            os.makedirs(src_real)
            os.makedirs(bin_dir)

            real_exe = os.path.join(src_real, "retrozilla.exe")
            with open(real_exe, "wb") as fh:
                fh.write(b"MZ-TEST")
            os.symlink(real_exe, os.path.join(bin_dir, "retrozilla.exe"))
            for name in ("xpcshell.exe", "example.exe", "foo.lib", "js3250.dll"):
                with open(os.path.join(bin_dir, name), "wb") as fh:
                    fh.write(b"x")

            count = package_win95_release.build_win32_zip(
                bin_dir, out_zip, "retrozilla-2.4.0-win32-pentium2"
            )
            self.assertGreaterEqual(count, 3)
            with zipfile.ZipFile(out_zip, "r") as zf:
                names = set(zf.namelist())
                self.assertIn("retrozilla-2.4.0-win32-pentium2/retrozilla.exe", names)
                self.assertIn("retrozilla-2.4.0-win32-pentium2/js3250.dll", names)
                self.assertIn("retrozilla-2.4.0-win32-pentium2/.autoreg", names)
                self.assertNotIn("retrozilla-2.4.0-win32-pentium2/xpcshell.exe", names)
                self.assertNotIn("retrozilla-2.4.0-win32-pentium2/example.exe", names)
                self.assertNotIn("retrozilla-2.4.0-win32-pentium2/foo.lib", names)
                self.assertEqual(zf.read("retrozilla-2.4.0-win32-pentium2/retrozilla.exe"), b"MZ-TEST")


if __name__ == "__main__":
    unittest.main()
