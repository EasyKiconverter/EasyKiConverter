"""验证格式工具的固定版本、缓存失效及命令行退出码。"""

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "python"))

import format_code


class FormatterPolicyTest(unittest.TestCase):
    def test_workflow_matches_project_pin(self):
        workflow = (ROOT / ".github/workflows/clang-format.yml").read_text(encoding="utf-8")
        self.assertIn(f"python -m pip install clang-format=={format_code.CLANG_FORMAT_VERSION}\n", workflow)

    def test_version_with_distribution_prefix(self):
        for prefix in ("", "Ubuntu "):
            result = subprocess.CompletedProcess([], 0, f"{prefix}clang-format version 21.1.8 (build 1)")
            with mock.patch("format_code.subprocess.run", return_value=result):
                self.assertEqual(format_code.clang_format_version(), "21.1.8")

    def test_check_rejects_unavailable_and_nonmatching_versions(self):
        for version in (None, "18.1.8", "21.1.8-rc1", "21.1.9"):
            with self.subTest(version=version), mock.patch(
                "format_code.clang_format_version", return_value=version
            ), mock.patch.object(format_code.CodeFormatter, "_find_files") as scan, mock.patch.object(
                sys, "argv", ["format_code.py", "--cpp", "--check"]
            ):
                with self.assertRaises(SystemExit) as result:
                    format_code.main()
                self.assertEqual(result.exception.code, 1)
                scan.assert_not_called()

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        (self.root / "src").mkdir()
        self.source = self.root / "src/example.cpp"
        self.source.write_text("int x;\n", encoding="utf-8")
        self.style = self.root / ".clang-format"
        self.style.write_text("IndentWidth: 4\n", encoding="utf-8")
        for patch in (
            mock.patch.object(format_code, "__file__", str(self.root / "tools/python/format_code.py")),
            mock.patch.object(format_code.CodeFormatter, "_setup_logging", return_value=mock.Mock()),
            mock.patch.object(format_code.CodeFormatter, "_find_qmlformat", return_value=None),
        ):
            patch.start()
            self.addCleanup(patch.stop)

    @mock.patch("format_code.clang_format_version", return_value=None)
    def test_qml_only_uses_its_own_version_and_config(self, _version):
        qml = self.root / "src/Test.qml"
        qml.write_text("Item {}\n", encoding="utf-8")
        style = self.root / ".qmlformat.json"
        style.write_text("{}", encoding="utf-8")
        formatter = format_code.CodeFormatter()
        formatter.qmlformat_version = "6.10.2"
        with mock.patch.object(formatter, "_format_qml_file", return_value=(True, False, None)) as run:
            self.assertTrue(formatter.format_qml(["src"]))
            self.assertTrue(formatter.format_qml(["src"]))
            self.assertEqual(run.call_count, 1)
            style.write_text('{"indentWidth": 4}', encoding="utf-8")
            self.assertTrue(formatter.format_qml(["src"]))
            formatter.qmlformat_version = "6.10.3"
            self.assertTrue(formatter.format_qml(["src"]))
            self.assertEqual(run.call_count, 3)

    @mock.patch("format_code.clang_format_version", return_value="21.1.8")
    @mock.patch.object(format_code.CodeFormatter, "_format_file", return_value=(True, False, None))
    def test_cache_depends_on_source_configuration_and_version(self, run, version):
        def format_once():
            self.assertTrue(format_code.CodeFormatter().format_cpp(["src"]))

        format_once()
        format_once()
        self.assertEqual(run.call_count, 1)
        self.style.write_text("IndentWidth: 2\n", encoding="utf-8")
        format_once()
        self.assertEqual(run.call_count, 2)
        self.source.write_text("int y;\n", encoding="utf-8")
        format_once()
        self.assertEqual(run.call_count, 3)
        with mock.patch.object(format_code, "CLANG_FORMAT_VERSION", "21.1.9"):
            version.return_value = "21.1.9"
            format_once()
        self.assertEqual(run.call_count, 4)

    @mock.patch("format_code.clang_format_version", return_value="21.1.8")
    def test_check_ignores_existing_cache_and_propagates_errors(self, _version):
        cache = self.root / "build/.cache/format_cache.json"
        with mock.patch.object(format_code.CodeFormatter, "_format_file", return_value=(True, False, None)):
            self.assertTrue(format_code.CodeFormatter().format_cpp(["src"]))
        before = cache.read_bytes()
        self.assertTrue(json.loads(before))
        for outcome in ((False, False, "timeout"), (True, True, None)):
            with mock.patch.object(format_code.CodeFormatter, "_format_file", return_value=outcome) as run, \
                    mock.patch.object(sys, "argv", ["format_code.py", "--check", "--cpp", "--dirs", "src"]):
                with self.assertRaises(SystemExit) as result:
                    format_code.main()
                self.assertEqual(result.exception.code, 1)
                run.assert_called_once()
                self.assertEqual(cache.read_bytes(), before)
