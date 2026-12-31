#!/usr/bin/env python3
"""验证 CI 变更范围分类器的安全边界。"""

import json
import os
import subprocess
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "python"))

from classify_ci_changes import changed_paths, classify_paths, deduplicate_version_push, parse_name_status_z


class ClassifyCiChangesTest(unittest.TestCase):
    """覆盖常见变更、异常路径以及删除和重命名场景。"""

    def test_document_only(self):
        for path in ("mkdocs.yml", "mkdocs.yaml"):
            result = classify_paths(["README.md", "docs/user/FAQ_en.md", path])
            self.assertEqual(result["classification"], "docs-only")
            self.assertFalse(result["run_full"])

    def test_classifier_only_does_not_request_full_build(self):
        result = classify_paths(
            ["tools/python/classify_ci_changes.py", "tests/python/test_classify_ci_changes.py"]
        )
        self.assertEqual(result["classification"], "classifier-only")
        self.assertFalse(result["run_full"])
        self.assertTrue(result["run_classifier_tests"])

    def test_document_and_classifier_changes_stay_out_of_full_build(self):
        result = classify_paths(["docs/developer/README.md", "tests/python/test_classify_ci_changes.py"])
        self.assertEqual(result["classification"], "docs-and-classifier-only")
        self.assertFalse(result["run_full"])
        self.assertTrue(result["docs_changed"])
        self.assertTrue(result["run_classifier_tests"])

    def test_other_python_tests_and_tools_remain_full_validation(self):
        for path in ("tests/python/test_other_tool.py", "tools/python/validate_ci_resources.py"):
            result = classify_paths([path, "tests/python/test_classify_ci_changes.py"])
            self.assertTrue(result["run_full"], path)

    def test_only_root_mkdocs_configuration_is_document_only(self):
        for path in ("Doxyfile", "mkdocs.yml", "mkdocs.yaml", "LICENSE", "NOTICE"):
            self.assertEqual(classify_paths([path])["classification"], "docs-only")
            self.assertFalse(classify_paths([path])["run_full"], path)
        for path in ("config/mkdocs.yml", "docs/mkdocs.yml", "mkdocs-prod.yml", ".github/mkdocs.yml"):
            self.assertTrue(classify_paths([path])["run_full"], path)

    def test_resource_only(self):
        result = classify_paths(["assets/logo.svg", "resources/icons/app.png"])
        self.assertEqual(result["classification"], "resources-only")
        self.assertFalse(result["run_full"])

    def test_qml_only(self):
        result = classify_paths(["src/ui/qml/MainWindow.qml"])
        self.assertEqual(result["classification"], "qml-only")
        self.assertTrue(result["run_ui"])
        self.assertFalse(result["run_full"])

    def test_code_cmake_workflow_and_mixed_changes_are_full(self):
        for paths in (
            ["src/core/ir/Footprint.cpp"],
            ["CMakeLists.txt"],
            [".github/workflows/build.yml"],
            ["README.md", "src/main.cpp"],
        ):
            self.assertTrue(classify_paths(paths)["run_full"], paths)

        mixed_ui_resources = classify_paths(["src/ui/qml/Main.qml", "resources/icons/app.svg"])
        self.assertFalse(mixed_ui_resources["run_full"])
        self.assertTrue(mixed_ui_resources["run_ui"])
        self.assertTrue(mixed_ui_resources["run_resources"])

    def test_required_check_entrypoint_categories(self):
        readme = classify_paths(["README.md"])
        self.assertEqual(readme["classification"], "docs-only")
        self.assertFalse(readme["run_full"])

        cpp = classify_paths(["src/core/ir/Footprint.cpp"])
        self.assertEqual(cpp["classification"], "full")
        self.assertTrue(cpp["run_full"])

        fixture = classify_paths(["tests/fixtures/easyeda/cad_basic.json"])
        self.assertEqual(fixture["classification"], "full")
        self.assertTrue(fixture["run_full"])

    def test_deleted_and_renamed_files_are_kept_for_classification(self):
        raw = b"D\0docs/old.md\0R100\0README.md\0README_en.md\0"
        self.assertEqual(parse_name_status_z(raw), ["docs/old.md", "README.md", "README_en.md"])
        self.assertEqual(classify_paths(parse_name_status_z(raw))["classification"], "docs-only")

    def test_workflow_changes_request_workflow_validation(self):
        result = classify_paths([".github/workflows/build.yml"])
        self.assertTrue(result["run_workflow"])
        workflow_document = classify_paths([".github/workflows/WORKFLOW_DEPENDENCIES.md"])
        self.assertEqual(workflow_document["classification"], "docs-only")
        self.assertFalse(workflow_document["run_full"])
        self.assertFalse(workflow_document["run_workflow"])
        action_document = classify_paths([".github/actions/setup-env/README.md"])
        self.assertEqual(action_document["classification"], "docs-only")
        self.assertFalse(action_document["run_workflow"])

    def test_unknown_path_and_empty_diff_fail_safe(self):
        self.assertTrue(classify_paths(["component.without.known.extension"])["run_full"])
        self.assertTrue(classify_paths([])["safe_fallback"])
        self.assertTrue(classify_paths([])["run_full"])

    def test_missing_diff_revision_requests_full_validation(self):
        paths, fallback, reason = changed_paths("missing-base", "missing-head", Path.cwd())
        self.assertEqual(paths, [])
        self.assertTrue(fallback)
        self.assertIn("无法读取完整 diff", reason)


class ReleasePushTest(unittest.TestCase):
    """发布 PR 覆盖同一提交才允许跳过版本 push。"""

    def setUp(self):
        self.env = {
            "GITHUB_EVENT_NAME": "push",
            "GITHUB_REF_TYPE": "branch",
            "GITHUB_REF_NAME": "v3.1.15",
            "GITHUB_REPOSITORY": "example/project",
            "GITHUB_SHA": "1" * 40,
            "GH_TOKEN": "test",
        }
        self.pr = {
            "number": 259,
            "state": "OPEN",
            "baseRefName": "master",
            "headRefName": self.env["GITHUB_REF_NAME"],
            "headRefOid": self.env["GITHUB_SHA"],
            "mergeable": "MERGEABLE",
            "headRepository": {"nameWithOwner": self.env["GITHUB_REPOSITORY"]},
        }
        patch = mock.patch("classify_ci_changes.subprocess.run")
        self.api = patch.start()
        self.addCleanup(patch.stop)

    def classify(self, nodes, paths=("src/main.cpp",), **env):
        response = {"data": {"repository": {"pullRequests": {"nodes": nodes}}}}
        self.api.return_value.stdout = json.dumps(response)
        values = classify_paths(list(paths))
        with mock.patch.dict(os.environ, {**self.env, **env}, clear=True):
            deduplicate_version_push(values, self.env["GITHUB_SHA"])
        return values

    def test_legacy_and_two_part_versions_suppress_only_duplicate_work(self):
        paths = ("src/main.cpp", "src/main.qml", "assets/icon.svg", "tools/python/classify_ci_changes.py")
        for branch in ("v3.1.15", "v3.2", "v10.12"):
            with self.subTest(branch=branch):
                result = self.classify([{**self.pr, "headRefName": branch}], paths, GITHUB_REF_NAME=branch)
                self.assertEqual(result["duplicate_release_pr"], 259)
                self.assertEqual(result["classification"], classify_paths(list(paths))["classification"])
                for key in ("run_full", "run_ui", "run_resources", "run_classifier_tests"):
                    self.assertFalse(result[key])

    def test_no_match_no_skip(self):
        for fields in (
            {"headRefOid": "2" * 40}, {"state": "CLOSED"}, {"baseRefName": "dev"},
            {"headRefName": "v3.2"}, {"headRepository": {"nameWithOwner": "fork/project"}},
            {"headRepository": None}, {"mergeable": "CONFLICTING"}, {"mergeable": "UNKNOWN"},
        ):
            with self.subTest(fields=fields):
                self.assertTrue(self.classify([{**self.pr, **fields}])["run_full"])
        self.assertTrue(self.classify([])["run_full"])

    def test_other_events_never_query(self):
        for event in ("pull_request", "workflow_dispatch", "schedule", "workflow_call"):
            self.assertTrue(self.classify([self.pr], GITHUB_EVENT_NAME=event)["run_full"])
        for ref in ("master", "dev", "version-fix", "v3.2-rc1", "fix/v3.1.15"):
            self.assertTrue(self.classify([self.pr], GITHUB_REF_NAME=ref)["run_full"])
        self.assertTrue(self.classify([self.pr], GITHUB_REF_TYPE="tag")["run_full"])
        self.assertTrue(self.classify([self.pr], GITHUB_SHA="2" * 40)["run_full"])
        self.assertTrue(self.classify([self.pr], GH_TOKEN="")["run_full"])
        self.api.assert_not_called()

    def test_query_failure_keeps_original_scope(self):
        for error in (FileNotFoundError(), subprocess.TimeoutExpired("gh", 10),
                      subprocess.CalledProcessError(1, "gh")):
            self.api.side_effect = error
            for paths in (["src/main.cpp"], ["README.md"], ["src/main.qml"], []):
                self.assertEqual(self.classify([], paths), classify_paths(paths))

    def test_invalid_or_partial_response_never_skips(self):
        with mock.patch.dict(os.environ, self.env, clear=True):
            for payload in ("not json", "null", '{"data":null}', '{"errors":[{}],"data":{}}'):
                self.api.return_value.stdout = payload
                result = classify_paths(["src/main.cpp"])
                deduplicate_version_push(result, self.env["GITHUB_SHA"])
                self.assertTrue(result["run_full"])

    def test_workflow_wiring(self):
        workflows = Path(__file__).resolve().parents[2] / ".github/workflows"
        # 版本分支 push 入口：Build/Test 保留 push + 路径忽略
        for filename in ("build.yml", "test.yml"):
            text = (workflows / filename).read_text(encoding="utf-8")
            push = text.split("  push:\n", 1)[1]
            self.assertIn("branches: ['v[0-9]+.[0-9]+', 'v[0-9]+.[0-9]+.[0-9]+']", push)
            self.assertIn("paths-ignore:", push)
            # PR 路径已迁移到 pr-ci.yml，避免双入口重复矩阵
            self.assertNotIn("pull_request:", text.split("  workflow_dispatch:", 1)[0])
            self.assertIn("workflow_call:", text)
            self.assertIn("skip_review_gate", text)
            scope = text.split("  change-scope:", 1)[1]
            self.assertIn("pull-requests: read", scope)
            self.assertIn("--deduplicate-version-push", scope)
            self.assertIn("github.event_name == 'push' && github.token", scope)

        # 轻量快速检查仍直接挂在 pull_request 上
        clang = (workflows / "clang-format.yml").read_text(encoding="utf-8")
        self.assertIn("pull_request:", clang)
        self.assertIn("--deduplicate-version-push", clang)

        # PR 编排入口：分类 + 人工初审 + workflow_call Build/Test + 汇总检查
        pr_ci = (workflows / "pr-ci.yml").read_text(encoding="utf-8")
        self.assertIn("pull_request:", pr_ci)
        self.assertNotIn("environment: external-pr-build-approval", pr_ci)
        self.assertIn("tools/python/pr_ci_comment.py", pr_ci)
        # preflight 不挂 Environment（会导致 startup_failure），改为读取共享 PR CI 放行
        self.assertIn("pr_ci_comment", (workflows / "release-preflight.yml").read_text(encoding="utf-8"))
        self.assertIn("pr_review_gate.py", pr_ci)
        self.assertIn("uses: ./.github/workflows/build.yml", pr_ci)
        self.assertIn("uses: ./.github/workflows/test.yml", pr_ci)
        # 权威结果为同名 Check Run；Job 显示名 Aggregate verification 避免双状态
        self.assertIn("name: 'Aggregate verification'", pr_ci)
        self.assertIn('check_run_lifecycle.py', pr_ci)
        self.assertIn('--name "PR Validation"', pr_ci)
        self.assertIn("skip_review_gate: true", pr_ci)


if __name__ == "__main__":
    unittest.main()
