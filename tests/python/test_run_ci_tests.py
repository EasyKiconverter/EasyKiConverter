"""Regression tests for CI test selection and target building."""

import json
import os
import subprocess
import sys
import unittest
from pathlib import Path
from unittest import mock


sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "python"))
import run_ci_tests


class RunCiTestsTest(unittest.TestCase):
    def run_selection(self, scope="all", name="", build=True):
        """Capture CTest and CMake invocations for a selected scope."""
        listing = {"tests": [{"name": "test_first"}, {"name": "test_second"}]}
        result = subprocess.CompletedProcess([], 0, stdout=json.dumps(listing))
        argv = ["run_ci_tests.py", "build", "--build-only" if build else "--run-only"]
        with mock.patch.object(sys, "argv", argv), mock.patch.dict(
            os.environ, {"CI_TEST_SCOPE": scope, "CI_TEST_NAME": name}, clear=True
        ), mock.patch.object(run_ci_tests.subprocess, "run", return_value=result) as run:
            run_ci_tests.main()
        return run.call_args_list

    def test_exact_name_overrides_scope(self):
        calls = self.run_selection("fast", "test_first")
        self.assertIn("^test_first$", calls[0].args[0])
        self.assertNotIn("-L", calls[0].args[0])
        self.assertEqual(calls[1].args[0][-2:], ["test_first", "test_second"])

    def test_label_filters_execution(self):
        calls = self.run_selection("integration", build=False)
        self.assertIn("^integration$", calls[0].args[0])
        self.assertIn("--no-tests=error", calls[0].args[0])

    def test_smoke_uses_curated_targets(self):
        calls = self.run_selection("smoke")
        self.assertIn("^(test_text_parsers|test_cadstar_parser|test_pcad_parser)$", calls[0].args[0])

    def test_invalid_name_is_rejected(self):
        with self.assertRaises(SystemExit):
            self.run_selection(name="test_.*")

    def test_empty_selection_fails_before_build(self):
        result = subprocess.CompletedProcess([], 0, stdout=json.dumps({"tests": []}))
        with mock.patch.object(sys, "argv", ["run_ci_tests.py", "build", "--build-only"]), mock.patch.dict(
            os.environ, {"CI_TEST_SCOPE": "all", "CI_TEST_NAME": ""}, clear=True
        ), mock.patch.object(run_ci_tests.subprocess, "run", return_value=result) as run:
            with self.assertRaisesRegex(ValueError, "No CTest tests"):
                run_ci_tests.main()
        self.assertEqual(run.call_count, 1)


if __name__ == "__main__":
    unittest.main()
