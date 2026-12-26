# SPDX-License-Identifier: MIT
import hashlib
import json
import os
import pathlib
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import check_repo
import trinity

GUEST = r'''
import json, os, pathlib, sys, time
what = sys.argv[1]
if what == "version": print("guest 1.2")
if what == "fail": sys.exit(3)
if what == "hang": time.sleep(60)
if what in ("title", "crash", "black"):
    logs = pathlib.Path(os.environ["UCL_DATA_ROOT"]) / "T" / "logs"; logs.mkdir(parents=True)
    (logs / "report.json").write_text(json.dumps({"exit_code": 0, "crash": "at 0" if what == "crash" else None,
        "d3d12": {"presents": 0 if what == "black" else 60, "backend": "real"}}))
'''


class Checks(unittest.TestCase):
    def setUp(self):
        self.root = pathlib.Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.root, True)
        self.guest = self.root / "guest.py"
        self.guest.write_text(GUEST)
        (self.root / "work").mkdir()

    def run_one(self, what, titles=None, free=lambda: 8 << 30, **check):
        check = {"name": what, "args": [str(self.guest), what]} | check
        return trinity.run_check(check, sys.executable, self.root / "work", titles or {}, free)

    def manifest(self, content=b"program", **change):
        (self.root / "components").mkdir()
        (self.root / "program").write_bytes(content)
        c = {"name": "x", "guest": "windows", "file": "x.exe", "size": len(content),
             "sha256": hashlib.sha256(content).hexdigest(), "commit": "0"} | change
        lines = "\n".join(f"{k} = {json.dumps(v)}" for k, v in c.items())
        (self.root / "components" / "x.toml").write_text("[component]\n" + lines + "\n")
        (self.root / "local.toml").write_text(f"[components]\nx = {json.dumps(str(self.root / 'program'))}\n")
        return trinity.load_component("x", self.root)[0], trinity.load_local(self.root)

    def test_the_right_file_is_accepted(self):
        self.assertEqual(trinity.verify(*self.manifest()), self.root / "program")

    def test_another_size_and_another_content_are_refused(self):
        with self.assertRaisesRegex(trinity.Problem, "7 bytes, the manifest says 8"):
            trinity.verify(*self.manifest(size=8))
        shutil.rmtree(self.root / "components")
        with self.assertRaisesRegex(trinity.Problem, "SHA-256"):
            trinity.verify(*self.manifest(sha256="0" * 64))

    def test_no_path_and_no_file_are_said(self):
        component, local = self.manifest()
        with self.assertRaisesRegex(trinity.Problem, "no path in local.toml"):
            trinity.verify(component, {})
        (self.root / "program").unlink()
        with self.assertRaisesRegex(trinity.Problem, "does not exist"):
            trinity.verify(component, local)

    def test_exit_code_and_output_are_judged(self):
        self.assertEqual(self.run_one("version", exit=0, stdout=r"^guest \d")["result"], "passed")
        self.assertIn("does not match", self.run_one("version", exit=0, stdout="^other")["why"])
        self.assertIn("exit code 3, expected 0", self.run_one("fail", exit=0)["why"])
        self.assertEqual(self.run_one("fail", exit_not=0)["result"], "passed")
        self.assertIn("must fail", self.run_one("version", exit_not=0)["why"])

    def test_a_hanging_guest_is_stopped(self):
        r = self.run_one("hang", seconds=1)
        self.assertEqual((r["result"], r["why"]), ("failed", "no end after 1 s"))
        self.assertLess(r["seconds"], 20)

    def test_a_title_run_ends_when_memory_is_short(self):
        r = self.run_one("hang", level="title", free=lambda: 1 << 20)
        self.assertIn("of memory left", r["why"])

    def test_a_title_must_draw_and_not_crash(self):
        self.assertEqual(self.run_one("title", report=True)["result"], "passed")
        self.assertIn("crashed", self.run_one("crash", report=True)["why"])
        self.assertIn("no frame", self.run_one("black", report=True)["why"])
        self.assertIn("no report", self.run_one("version", report=True)["why"])

    def test_a_missing_title_is_not_a_success(self):
        r = self.run_one("title", title="sample")
        self.assertEqual(r["result"], "not run")

    def test_the_computer_is_looked_at_first(self):
        plenty = 9 << 30
        self.assertIsNone(trinity.refuse_to_start("title", {"explorer.exe"}, plenty))
        self.assertIn("WSL", trinity.refuse_to_start("basic", {"vmmemwsl"}, plenty))
        self.assertIn("ucl-library.exe", trinity.refuse_to_start("basic", {"ucl-library.exe"}, plenty))
        self.assertIn("needed", trinity.refuse_to_start("title", set(), 4 << 30))
        self.assertIsNone(trinity.refuse_to_start("basic", set(), 4 << 30))

    def test_reports_hold_no_private_paths(self):
        local = {"components": {"x": str(self.root / "program")}}
        told = json.dumps(trinity.private_paths_out({"a": [f"at {self.root / 'program'} and {pathlib.Path.home()}"]}, local))
        self.assertEqual(told, json.dumps({"a": ["at <x> and <home>"]}))


class Manifests(unittest.TestCase):
    def test_every_manifest_loads_and_names_no_path(self):
        for path in (trinity.ROOT / "components").glob("*.toml"):
            component, checks = trinity.load_component(path.stem)
            self.assertEqual(component["name"], path.stem)
            self.assertRegex(component["commit"], "^[0-9a-f]{40}$")
            self.assertTrue(checks)
            self.assertNotRegex(path.read_text(encoding="utf-8"), r"[A-Za-z]:[\\/]|\d+\.\d+\.\d+\.\d+")


class Guard(unittest.TestCase):
    def test_what_must_not_be_here_is_found(self):
        def found(text):
            return [p.split(": ", 1)[1] for p in check_repo.problems_in("f", text)]
        address = ".".join(["192", "168", "7", "7"])
        self.assertEqual(found(f"ftp {address}".encode()), ["a private IP address"])
        self.assertEqual(found(b"see C:" + b"\\Users\\someone\\x"), ["a home folder"])
        self.assertEqual(found(b"see E:" + b"\\work"), ["a drive path"])
        self.assertEqual(found(b"some.one" + b"@example.org"), ["an e-mail address"])
        self.assertEqual(found(b"MZ\0"), ["binary file"])
        self.assertEqual(found(b"version 12.40.13.60, C:\\path\\to, C:\\UCL\\games"), [])


if __name__ == "__main__":
    unittest.main()
