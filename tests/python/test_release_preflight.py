"""验证发布前打包和正式发布之间的权限、制品及审批边界。"""

import os
import subprocess
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path
from unittest import mock

from tools.python import classify_ci_changes as scope

ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = ROOT / ".github/workflows"


class ReleasePreflightTests(unittest.TestCase):
    def test_candidate_is_read_only_and_uses_same_validator(self):
        candidate = (WORKFLOWS / "release-preflight.yml").read_text(encoding="utf-8")
        release = (WORKFLOWS / "release.yml").read_text(encoding="utf-8")
        self.assertNotIn(": write", candidate)
        self.assertNotIn("gh release", candidate)
        self.assertIn("github.event.pull_request.head.repo.full_name == github.repository", candidate)
        self.assertNotIn("pull_request:", release)
        for workflow in (candidate, release):
            self.assertIn("uses: ./.github/actions/verify-release-assets", workflow)
        for platform in ("linux", "macos", "windows"):
            self.assertIn(f"uses: ./.github/workflows/pack-{platform}.yml", candidate)
        self.assertEqual(candidate.count("target_sha: ${{ github.sha }}"), 3)
        self.assertEqual(candidate.count("preflight: true"), 3)

    def test_platform_contract(self):
        mac = (WORKFLOWS / "pack-macos.yml").read_text(encoding="utf-8")
        self.assertIn('lipo "$EXECUTABLE_PATH" -verify_arch "${{ matrix.dist.arch }}"', mac)
        linux = (WORKFLOWS / "pack-linux.yml").read_text(encoding="utf-8")
        self.assertIn("libopengl0 libgl1 libegl1", linux)
        for fmt in ("deb", "rpm", "archlinux"):
            self.assertIn("format: " + fmt, linux)

    def test_version_pull_request_keeps_full_validation_for_document_only_diff(self):
        for source, expected in (("v3.1.15", True), ("v3.2", True), ("fix/typo", False)):
            env = dict(GITHUB_EVENT_NAME="pull_request", GITHUB_BASE_REF="master", GITHUB_HEAD_REF=source)
            with self.subTest(source=source), mock.patch.dict(os.environ, env), \
                    mock.patch.object(scope, "changed_paths", return_value=(["README.md"], False, "")), \
                    mock.patch.object(scope, "write_outputs") as emit, \
                    mock.patch.object(sys, "argv", ["classifier", "--deduplicate-version-push"]):
                self.assertEqual(scope.main(), 0)
                self.assertEqual(emit.call_args.args[0]["run_full"], expected)

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux release runner")
    def test_draft_only_and_failed_approval_lookup_prevent_publication(self):
        workflow = (WORKFLOWS / "release.yml").read_text(encoding="utf-8")
        self.assertIn("needs.stage-release.outputs.approval_ready == 'true'", workflow)
        self.assertIn("name: release-approval", workflow)
        approval = workflow.split("id: approval", 1)[1].split("run: |", 1)[1].split("\n  publish:", 1)[0]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for command in (["init", "-q"], ["commit", "--allow-empty", "-qm", "base"],
                            ["tag", "-a", "v3.1.15", "-m", "v3.1.15 [draft-only]"]):
                subprocess.run(["git", "-c", "user.name=test", "-c", "user.email=test@example.org",
                                *command], cwd=root, check=True)
            for event, response, expected in (
                ("push", "echo required_reviewers", "false"),
                ("workflow_dispatch", "return 1", "false"),
                ("workflow_dispatch", "true", "false"),
                ("workflow_dispatch", "echo required_reviewers", "true"),
            ):
                output = root / "result"
                output.write_text("")
                env = dict(os.environ, RELEASE_TAG="v3.1.15", GITHUB_REPOSITORY="test/project",
                           GITHUB_EVENT_NAME=event, GITHUB_OUTPUT=str(output),
                           GITHUB_STEP_SUMMARY=str(root / "summary"))
                script = "gh() { " + response + "; }\n" + textwrap.dedent(approval)
                subprocess.run(["bash", "-c", script], env=env, cwd=root, check=True, capture_output=True)
                self.assertEqual(output.read_text().strip(), "ready=" + expected)
