"""Linux 打包入口的程序身份、来源与安全失败回归。"""

import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path
from unittest import mock

from tools.python import verify_appdir as guard


@unittest.skipUnless(sys.platform.startswith("linux"), "Linux AppDir")
class AppDirTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.app = self.root / "build/EasyKiConverter.AppDir"
        self.binary = self.app / "usr/bin/easykiconverter"
        self.binary.parent.mkdir(parents=True)
        self.arch = platform.machine()
        self.source = {"commit": "a" * 40, "source_sha256": "b" * 64}

    def script(self, body):
        """使用真实子进程覆盖版本探测的退出码、输出及超时。"""
        self.binary.write_text("#!/bin/sh\n" + body, encoding="utf-8")
        self.binary.chmod(0o755)

    def test_exact_display(self):
        for actual, target in [
            ("3.1.15", "3.2"),
            ("3.2.0", "3.2"),
            ("3.2-rc1", "3.2"),
            ("3.2-dev.20261212.1", "3.2-dev.20261212.2"),
            ("3.2-dev.20261212.1+git.abcdef1", "3.2-dev.20261212.1+git.abcdef2"),
        ]:
            with self.subTest(actual=actual):
                self.script(f'test "$1" = --version && echo "EasyKiConverter {actual}"')
                guard.verify_artifact_version(self.binary, actual)
                with self.assertRaises(ValueError):
                    guard.verify_artifact_version(self.binary, target)

    def test_missing_and_nonexecutable(self):
        with self.assertRaises(ValueError):
            guard.verify_artifact_version(self.binary, "3.2")
        self.script("echo EasyKiConverter 3.2")
        self.binary.chmod(0o644)
        with self.assertRaises(ValueError):
            guard.verify_artifact_version(self.binary, "3.2")

    def test_failed_or_malformed_probe(self):
        self.script("echo EasyKiConverter 3.2; exit 1")
        with self.assertRaises(subprocess.CalledProcessError):
            guard.verify_artifact_version(self.binary, "3.2")
        for output in ("", "3.2", "EasyKiConverter 3.2; echo unexpected"):
            self.script("echo " + output)
            with self.assertRaises(ValueError):
                guard.verify_artifact_version(self.binary, "3.2")

    def test_probe_timeout(self):
        self.script("exec sleep 5")
        with self.assertRaises(subprocess.TimeoutExpired):
            guard.verify_artifact_version(self.binary, "3.2", timeout=0.1)

    def test_record_and_reuse(self):
        # 使用本机 ELF 验证架构和摘要，单独模拟其产品版本输出。
        shutil.copy(sys.executable, self.binary)
        with mock.patch.object(guard, "verify_artifact_version") as probe:
            args = [self.app, "3.2", self.arch, "Release", self.source]
            with self.assertRaises(ValueError):
                guard.verify_appdir(*args)
            guard.verify_appdir(*args, record=True)
            guard.verify_appdir(*args)
            self.assertEqual(probe.call_count, 2)
            for index, replacement in [
                (1, "3.3"),
                (2, "arm64" if guard.MACHINES[self.arch] == 62 else "amd64"),
                (3, "Debug"),
                (4, dict(self.source, commit="c" * 40)),
                (4, dict(self.source, source_sha256="d" * 64)),
            ]:
                changed = args.copy()
                changed[index] = replacement
                with self.assertRaises(ValueError):
                    guard.verify_appdir(*changed)
            with self.binary.open("ab") as stream:
                stream.write(b"changed")
            with self.assertRaises(ValueError):
                guard.verify_appdir(*args)
            self.assertEqual(probe.call_count, 2)

    def test_missing_runtime_library_stops_before_execution(self):
        shutil.copy(sys.executable, self.binary)
        args = [self.app, "3.1.15", self.arch, "Release", self.source]
        with mock.patch.object(guard, "verify_artifact_version") as probe:
            guard.verify_appdir(*args, record=True)
            probe.reset_mock()
            result = subprocess.CompletedProcess([], 0, "libOpenGL.so.0 => not found\n")
            with mock.patch.object(guard.subprocess, "run", return_value=result) as ldd:
                with self.assertRaisesRegex(ValueError, "libOpenGL.so.0"):
                    guard.verify_appdir(*args)
                self.assertEqual(ldd.call_args.args[0], ["ldd", str(self.binary.resolve())])
                self.assertEqual(ldd.call_args.kwargs["env"]["LD_LIBRARY_PATH"], str(self.app / "usr/lib"))
                probe.assert_not_called()

    def test_apprun_version_is_read_only(self):
        # 从两个打包入口读取实际启动脚本，隔离 HOME 检查版本探测的副作用。
        self.script('test "$1" = --version && echo "EasyKiConverter 3.1.15"')
        for name in (
            "tools/linux/build-packages.sh",
            ".github/workflows/pack-linux.yml",
        ):
            with self.subTest(name=name):
                template = (guard.ROOT / name).read_text(encoding="utf-8")
                script = re.search(
                    r"""/AppRun" << *'EOF'\n(.*?)^ *EOF$""",
                    template,
                    re.MULTILINE | re.DOTALL,
                )
                self.assertIsNotNone(script)
                launcher = self.app / "AppRun"
                launcher.write_text(
                    textwrap.dedent(script[1]).replace(
                        "__BINARY_NAME__", self.binary.name
                    ),
                    encoding="utf-8",
                )
                home = self.root / "home"
                result = subprocess.check_output(
                    ["bash", str(launcher), "--version"],
                    env=dict(os.environ, HOME=str(home), APPIMAGE="/example.AppImage"),
                    timeout=5,
                )
                self.assertEqual(result, b"EasyKiConverter 3.1.15\n")
                self.assertFalse(home.exists())

    def test_local_package_entry_preserves_unowned_cache(self):
        # 真实入口必须在安装工具或生成制品前停止，不能删除用户文件。
        for name in (
            "tools/linux/build-packages.sh",
            "tools/python/verify_appdir.py",
            "tools/python/versioning.py",
        ):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(guard.ROOT / name, path)
        shutil.copy(sys.executable, self.binary)
        (self.root / ".gitignore").write_text("/build/\n")
        (self.root / "VERSION.txt").write_text("3.2\n")
        for args in (
            ["init", "-q"],
            ["add", "."],
            [
                "-c",
                "user.name=test",
                "-c",
                "user.email=test@example.invalid",
                "commit",
                "-qm",
                "test",
            ],
        ):
            subprocess.run(["git", *args], cwd=self.root, check=True)
        before = guard.source_identity(self.root)
        (self.root / "VERSION.txt").write_text("3.3\n")
        self.assertNotEqual(before, guard.source_identity(self.root))
        for mode in ("deb", "appimage"):
            result = subprocess.run(
                ["bash", "tools/linux/build-packages.sh", mode],
                cwd=self.root,
                env=dict(os.environ, VERSION="3.2"),
                capture_output=True,
                timeout=10,
                check=False,
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("来源记录", result.stderr.decode())
            self.assertTrue(self.binary.is_file())
            self.assertFalse((self.root / "build/packages").exists())
