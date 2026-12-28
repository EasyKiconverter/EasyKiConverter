"""测试签名只允许手动触发，使用独立证书且不发布制品。"""

import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
FLOW = (ROOT / ".github/workflows/signpath-test.yml").read_text(encoding="utf-8")
SCRIPT = ROOT / "tools/python/signpath_test.ps1"


class SigningIsolationTest(unittest.TestCase):
    def test_manual_read_only(self):
        self.assertEqual(FLOW.split("\non:\n")[1].split("\n\n")[0].strip(), "workflow_dispatch:")
        self.assertIn("environment: windows-sign-test", FLOW)
        self.assertIn("preflight: true", FLOW)
        self.assertNotRegex(FLOW, r": write|release-signing|secrets: inherit|continue-on-error")
        self.assertEqual(re.findall(r"secrets\.(\w+)", FLOW), ["SIGNPATH_API_TOKEN"] * 2)
        for action in re.findall(r"uses: (?!\./)(\S+)", FLOW):
            self.assertRegex(action, r"@[0-9a-f]{40}$")

    def test_signed_payload_before_installer(self):
        self.assertEqual(FLOW.count("signing-policy-slug: test-signing"), 2)
        steps = ["portable --check --check-pe", "easyki-payload", "-Stage payload",
                 "id: unsigned-installer", "easyki-installer", "-Stage installer", "name: TEST-ONLY-"]
        offsets = [FLOW.index(step) for step in steps]
        self.assertEqual(offsets, sorted(offsets))
        for stage in ("payload", "installer"):
            self.assertIn(f"steps.unsigned-{stage}.outputs.artifact-id", FLOW)

    @unittest.skipUnless(os.name == "nt" and shutil.which("pwsh"), "需要 Windows PowerShell 7")
    def test_isolated_verifier(self):
        # 使用临时仓库和虚构指纹，所有失败路径均在操作证书存储前终止。
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            tools = root / "tools/python"
            tools.mkdir(parents=True)
            for source in (SCRIPT, SCRIPT.with_name("sign_windows.ps1")):
                shutil.copy(source, tools)
            (root / "VERSION.txt").write_text("3.1.16\n", encoding="utf-8")
            (root / "config").mkdir()
            trust = root / "config/update-trust.json"
            data = dict(publishers=["a" * 64], revoked=["b" * 64])
            trust.write_text(json.dumps(data), encoding="utf-8")
            env = dict(os.environ, GITHUB_ACTIONS="true", TEST_RUNNER="github-hosted",
                       GITHUB_EVENT_NAME="workflow_dispatch", UPDATE_CPU="x86_64",
                       RUNNER_TEMP=folder, GITHUB_ENV=str(root / "env"))

            def run(stage, pin, **overrides):
                return subprocess.run(["pwsh", "-NoProfile", "-File", str(tools / SCRIPT.name),
                                       "-Stage", stage], env=dict(env, TEST_PIN=pin, **overrides),
                                      capture_output=True, timeout=30)

            for pin in ("", "ff", "a" * 64, "b" * 64):
                self.assertNotEqual(run("prepare", pin).returncode, 0)
            pin = "c" * 64
            self.assertNotEqual(run("prepare", pin, TEST_RUNNER="self-hosted").returncode, 0)
            result = run("prepare", pin)
            self.assertEqual(result.returncode, 0, result.stderr)
            isolated = root / "signpath-check/config/update-trust.json"
            self.assertEqual(json.loads(isolated.read_text())["publishers"], [pin])
            self.assertRegex((root / "env").read_text(), r"EasyKiConverter-.*-TEST-ONLY-windows-x86_64-installer.exe")
            returned = root / "signpath-payload"
            returned.mkdir()
            (returned / "easykiconverter.exe").write_bytes(b"unsigned")
            result = run("payload", pin)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(b"pinned self-signed", result.stderr)
            self.assertEqual(json.loads(trust.read_text()), data)
