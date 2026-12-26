# SPDX-License-Identifier: MIT
import json
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import console
import trinity

INFO = {"file": "/app/guest.exe", "bench": "/app/bench", "title": "/app/games/sample",
        "identity": "Some.Title", "seconds": 60, "warmup": 5,
        "env": {"DEMO": "1"}, "app": "the app"}
OWN, OURS = b"the console's own", b"our build"
TITLE = {"a.exe": b"MZ", "b.config": b"<Game/>"}
QUEUE = "/app/bench/request.toml"


class Cut(OSError):
    pass


class FakeConsole:
    """Files in a dict. `cut` = the connection is lost at that change (1 is the first)."""

    def __init__(self):
        self.files, self.changes, self.cut = {INFO["file"]: OWN}, 0, None

    def change(self):
        self.changes += 1
        if self.changes == self.cut:
            raise Cut("cut off")

    def exists(self, path):
        return path in self.files

    def read(self, path):
        return self.files[path]

    def write(self, path, data):
        self.change()
        self.files[path] = data

    def rename(self, old, new):
        self.change()
        self.files[new] = self.files.pop(old)

    def delete(self, path):
        self.change()
        del self.files[path]

    def folder(self, path):
        self.change()
        if path == INFO["title"]:
            self.files[path] = None

    def remove_folder(self, path):
        self.change()
        if any(f.startswith(path + "/") for f in self.files):
            raise OSError("not empty")
        del self.files[path]


class Swap(unittest.TestCase):
    def setUp(self):
        self.there = FakeConsole()
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = pathlib.Path(temp.name) / "c"

    def put(self):
        return console.put(self.there, INFO, OURS, TITLE, self.folder)

    def restore(self):
        console.restore(self.there, INFO, self.folder)

    def test_a_whole_test_leaves_the_console_as_it_was(self):
        run = self.put()
        self.assertEqual(self.there.files[INFO["file"]], OURS)
        self.assertEqual(self.there.files["/app/games/sample/a.exe"], b"MZ")
        self.assertIn(f'run = "{run}"', self.there.files[QUEUE].decode())
        self.assertIsNone(console.result(self.there, INFO, self.folder))
        del self.there.files[QUEUE]  # the app took it
        self.there.files[f"/app/bench/results/{run}/Some.Title.json"] = b'{"status": "ok"}'
        self.assertEqual(console.result(self.there, INFO, self.folder), {"status": "ok"})
        self.restore()
        self.assertEqual({k: v for k, v in self.there.files.items() if "results" not in k}, {INFO["file"]: OWN})

    def test_cut_off_anywhere_it_can_be_undone(self):
        self.put()
        steps = self.there.changes
        self.assertGreater(steps, 4)
        for step in range(1, steps + 1):
            with self.subTest(step=step):
                self.setUp()
                self.there.cut = step
                self.assertRaises(Cut, self.put)
                self.restore()
                self.assertEqual(self.there.files, {INFO["file"]: OWN})

    def test_a_restore_that_was_cut_off_can_be_repeated(self):
        self.put()
        put = self.there.changes
        self.restore()
        steps = self.there.changes - put
        self.assertGreater(steps, 4)
        for step in range(1, steps + 1):
            with self.subTest(step=step):
                self.setUp()
                self.put()
                self.there.cut = self.there.changes + step
                self.assertRaises(Cut, self.restore)
                self.restore()
                self.assertEqual(self.there.files, {INFO["file"]: OWN})

    def test_nothing_of_others_is_touched(self):
        self.there.files[QUEUE] = b'run = "other"'
        self.assertRaises(trinity.Problem, self.put)
        self.assertEqual(self.there.changes, 0)
        del self.there.files[QUEUE]
        self.there.files[INFO["title"]] = None
        self.assertRaises(trinity.Problem, self.put)
        self.assertEqual(self.there.changes, 0)
        del self.there.files[INFO["title"]]
        self.put()
        self.assertRaises(trinity.Problem, self.put)
        self.there.files[QUEUE] = b'run = "other"'
        self.there.files[INFO["file"]] = b"somebody else's"
        changes = self.there.changes
        self.assertRaises(trinity.Problem, self.restore)
        self.assertEqual(self.there.changes, changes)
        self.assertEqual(self.there.files[QUEUE], b'run = "other"')


if __name__ == "__main__":
    unittest.main()
