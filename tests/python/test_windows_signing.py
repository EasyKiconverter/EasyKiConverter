"""Windows 签名服务选择、工作流边界与回传校验，离线运行。"""

import json
from pathlib import Path
import re
import tempfile
import unittest
from unittest.mock import patch

from tools.python import windows_signing as win

ROOT = Path(__file__).resolve().parents[2]


class SigningProviderTest(unittest.TestCase):
    def setUp(self):
        self.config = dict(stable="signpath", beta="signpath", nightly="manual")
        self.trust = {k: [] for k in ("stable", "beta", "nightly", "publishers", "revoked")}

    def test_manual_until_trusted(self):
        for channel in win.LIFETIME:
            self.assertEqual(win.provider(self.trust, self.config, channel), "manual")
        self.trust["stable"] = ["a" * 64]
        with self.assertRaises(ValueError):
            win.provider(self.trust, self.config, "stable")
        self.trust["publishers"] = ["b" * 64]
        for name in ("signpath", "pfx"):
            self.assertEqual(win.provider(self.trust, dict(self.config, stable=name), "stable"), name)
        for name in ("manual", "unsupported"):
            with self.assertRaises(ValueError):
                win.provider(self.trust, dict(self.config, stable=name), "stable")
        self.trust["revoked"] = self.trust["publishers"]
        with self.assertRaises(ValueError):
            win.provider(self.trust, self.config, "stable")

    def test_provider_is_reviewed_and_no_unattended_foundation_signing(self):
        with self.assertRaises(ValueError):
            win.provider(self.trust, dict(self.config, nightly="signpath"), "nightly")
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "provider.json"
            with patch.object(win, "CONFIG", path):
                path.write_text(json.dumps(self.config), encoding="utf-8")
                self.assertEqual(win.load_providers(), self.config)
                path.write_text('{"stable":"signpath","stable":"pfx"}', encoding="utf-8")
                with self.assertRaises(ValueError):
                    win.load_providers()

    def test_two_stage_approval_and_artifact_isolation(self):
        workflow = (ROOT / ".github/workflows/pack-windows.yml").read_text(encoding="utf-8")
        build, job = workflow.split("\n  sign-windows:\n")
        self.assertNotIn("SIGNPATH_API_TOKEN", build)
        self.assertIn("actions: read", job)
        self.assertEqual(job.count("secrets.SIGNPATH_API_TOKEN"), 2)
        self.assertEqual(len(re.findall(r"SignPath/github-action-submit-signing-request@[a-f0-9]{40} ", job)), 2)
        for stage in ("payload", "installer"):
            self.assertIn("artifact-configuration-slug: easyki-" + stage, job)
            self.assertIn("steps.unsigned-" + stage + ".outputs.artifact-id", job)
            self.assertLess(job.index("id: unsigned-" + stage), job.index("-Stage " + stage + " -SignedDirectory"))
        self.assertEqual(job.count("wait-for-completion: true"), 2)
        self.assertEqual(job.count("steps.provider.outputs.provider == 'pfx'"), 2)
        self.assertNotIn("continue-on-error", job)
        payload = job.split("id: unsigned-payload")[1].split("- name: Request approved")[0]
        self.assertEqual(re.findall(r"windows-input/(\S+)", payload),
                         ["easykiconverter.exe", "easyki-log-worker.exe", "easyki-update-worker.exe"])
        self.assertLess(job.index("-Stage payload -SignedDirectory"), job.index("Compress-Archive"))
        self.assertLess(job.index("-Stage installer -SignedDirectory"), job.index("Get-FileHash"))
        self.assertIn("actions: read", (ROOT / ".github/workflows/release.yml").read_text(
            encoding="utf-8").split("  package-windows:")[1].split("  package-macos:")[0])
