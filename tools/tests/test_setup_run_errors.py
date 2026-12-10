#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Unit tests for Runner.run() child-process error reporting.

The launcher captures xc3_setup.py's stdout into <install>/setup.log and tells the user its last
lines say why a step failed. Child output only streamed into <install>/setup/setup.log, so a
failing zig c++ link left <install>/setup.log with no error message (issue #21).
"""
import contextlib
import importlib.util
import io
import os
import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


def load_setup():
    spec = importlib.util.spec_from_file_location("xc3_setup", ROOT / "tools" / "setup" / "xc3_setup.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class RunnerErrorOutputTest(unittest.TestCase):
    def setUp(self):
        self.setup = load_setup()
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.install = pathlib.Path(self.tmp.name)
        self.runner = self.setup.Runner(self.install, dry=False)

    def test_failed_command_echoes_tail_and_redacts_home(self):
        home = os.path.expanduser("~")
        script = self.install / "fail_script.py"
        script.write_text(
            "import sys\n"
            "for i in range(30):\n"
            "    print(f'line {i}: %s/secret.o' % sys.argv[1])\n"
            "print('lld-link: error: out of memory', file=sys.stderr)\n"
            "sys.exit(1)\n",
            encoding="utf-8",
        )
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = self.runner.run([sys.executable, str(script), home])
        self.assertEqual(rc, 1)
        out = buf.getvalue()
        self.assertIn("lld-link: error: out of memory", out)
        self.assertIn("6 earlier line(s) omitted", out)
        self.assertIn("command exited 1", out)
        if home:
            self.assertNotIn(home, out)
            self.assertIn("%USERPROFILE%", out)
        # Detailed log keeps all lines without duplicating the tail block.
        detail = self.runner.log_path.read_text(encoding="utf-8")
        self.assertEqual(detail.count("lld-link: error: out of memory"), 1)
        self.assertIn("line 0:", detail)

    def test_successful_command_does_not_echo_child_output_to_stdout(self):
        script = self.install / "ok_script.py"
        script.write_text("print('noisy ok line')\n", encoding="utf-8")
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = self.runner.run([sys.executable, str(script)])
        self.assertEqual(rc, 0)
        self.assertNotIn("noisy ok line", buf.getvalue())
        self.assertIn("noisy ok line", self.runner.log_path.read_text(encoding="utf-8"))

    def test_failed_command_with_no_output_reports_exit_code(self):
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = self.runner.run([sys.executable, "-c", "import sys; sys.exit(2)"])
        self.assertEqual(rc, 2)
        self.assertIn("command exited 2 with no output", buf.getvalue())


if __name__ == "__main__":
    unittest.main()
