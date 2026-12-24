"""检查 Windows 更新分发标记以及共用暂存目录的身份切换。"""

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from tools.python.update_distribution import identity


class DistributionTests(unittest.TestCase):
    def test_reused_staging_directory(self):
        # 安装程序打包后，MSIX 必须替换原来的身份。
        script = Path(__file__).resolve().parents[2] / "tools/python/update_distribution.py"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)  # 隔离的打包目录。
            (root / "easykiconverter.exe").touch()
            # 不允许将缺少安装助手的目录标记为可执行升级的安装版。
            missing = subprocess.run(
                [sys.executable, str(script), directory, "v3.1.16", "x86_64", "installer"],
                capture_output=True,
            )
            self.assertNotEqual(missing.returncode, 0)
            self.assertFalse((root / "distribution.json").exists())
            (root / "easyki-update-worker.exe").touch()
            for kind in ("installer", "msix", "portable"):
                subprocess.run(
                    [sys.executable, str(script), directory, "v3.1.16", "x86_64", kind],
                    check=True,
                )
                data = json.loads((root / "distribution.json").read_text(encoding="utf-8"))
                self.assertEqual(data["distribution"], kind)
                self.assertEqual(data["channel"], "stable")
                self.assertEqual(data["version"], "3.1.16")
                self.assertEqual(data["architecture"], "x86_64")
            # 校验解包结果时不得覆写原始身份。
            command = [sys.executable, str(script), directory, "3.1.16", "x86_64", "portable", "--check"]
            subprocess.run(command, check=True)
            command[4] = "arm64"
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)
            self.assertEqual(json.loads((root / "distribution.json").read_text(encoding="utf-8")), data)

    def test_channel_and_invalid_identity(self):
        # 夜间构建只能分发便携包。
        version = "3.1.16-dev.20261221.801+git.8c2f06f47489"
        self.assertEqual(identity(version, "arm64", "portable")["channel"], "nightly")
        for args in (
            (version, "arm64", "installer"),
            ("3.1.16-rc.1", "arm64", "msix"),
            ("3.1.16", "x86", "portable"),
            ("3.1.16", "arm64", "unknown"),
            ("invalid", "arm64", "portable"),
        ):
            with self.subTest(args=args), self.assertRaises(ValueError):
                identity(*args)
