#!/usr/bin/env python3
"""pr_review_gate 门禁决策回归测试。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "python"))

from pr_review_gate import (  # noqa: E402
    decision_from_classification,
    is_approval_event_valid,
    should_skip_duplicate_run,
    write_github_outputs,
)


class DecisionFromClassificationTest(unittest.TestCase):
    """分类 → 门禁决策。"""

    def test_docs_only_skips_gate(self) -> None:
        decision = decision_from_classification("docs-only", head_sha="aaa")
        self.assertFalse(decision.needs_review_gate)
        self.assertFalse(decision.should_run_full)
        self.assertFalse(decision.should_run_ui)

    def test_full_without_approval_waits(self) -> None:
        decision = decision_from_classification("full", head_sha="abc123")
        self.assertTrue(decision.needs_review_gate)
        self.assertTrue(decision.should_run_full)
        self.assertIn("等待 /ci-approved", decision.reason)

    def test_qml_only_requires_ui_but_skips_full(self) -> None:
        decision = decision_from_classification("qml-only", head_sha="abc")
        self.assertTrue(decision.needs_review_gate)
        self.assertFalse(decision.should_run_full)
        self.assertTrue(decision.should_run_ui)

    def test_approved_sha_mismatch_requires_new_review(self) -> None:
        decision = decision_from_classification(
            "full", head_sha="newsha", approved_sha="oldsha"
        )
        self.assertTrue(decision.needs_review_gate)
        self.assertFalse(decision.approval_valid)

    def test_approved_sha_match_releases_gate(self) -> None:
        decision = decision_from_classification(
            "full", head_sha="same", approved_sha="same"
        )
        self.assertFalse(decision.needs_review_gate)
        self.assertTrue(decision.approval_valid)
        self.assertTrue(decision.should_run_full)

    def test_safe_fallback_forces_heavy_and_gate(self) -> None:
        decision = decision_from_classification(
            "docs-only", head_sha="x", safe_fallback=True, run_full=True, run_ui=True
        )
        self.assertTrue(decision.needs_review_gate)
        self.assertTrue(decision.should_run_full)
        self.assertTrue(decision.safe_fallback)

    def test_unknown_classification_is_heavy(self) -> None:
        decision = decision_from_classification("not-a-real-class", head_sha="x")
        self.assertTrue(decision.needs_review_gate)
        self.assertTrue(decision.should_run_full)
        self.assertTrue(decision.safe_fallback)

    def test_resources_only_skips_gate(self) -> None:
        decision = decision_from_classification("resources-only", head_sha="x")
        self.assertFalse(decision.needs_review_gate)
        self.assertFalse(decision.should_run_full)

    def test_classifier_only_skips_gate(self) -> None:
        decision = decision_from_classification("classifier-only", head_sha="x")
        self.assertFalse(decision.needs_review_gate)


class ApprovalEventTest(unittest.TestCase):
    """审批事件合法性。"""

    def test_maintainer_may_approve_own_pr(self) -> None:
        ok, reason = is_approval_event_valid(
            "workflow_dispatch",
            actor="alice",
            actor_is_associate=True,
            author="alice",
            head_sha="h1",
            event_sha="h1",
        )
        self.assertTrue(ok)
        self.assertIn("允许", reason)

    def test_unprivileged_actor_rejected(self) -> None:
        ok, reason = is_approval_event_valid(
            "workflow_dispatch",
            actor="mallory",
            actor_is_associate=False,
            author="alice",
            head_sha="h1",
            event_sha="h1",
        )
        self.assertFalse(ok)
        self.assertIn("无放行权限", reason)

    def test_sha_mismatch_rejected(self) -> None:
        ok, reason = is_approval_event_valid(
            "workflow_dispatch",
            actor="bob",
            actor_is_associate=True,
            author="alice",
            head_sha="head-now",
            event_sha="head-then",
        )
        self.assertFalse(ok)
        self.assertIn("不一致", reason)

    def test_draft_pr_rejected(self) -> None:
        ok, reason = is_approval_event_valid(
            "workflow_dispatch",
            actor="bob",
            actor_is_associate=True,
            author="alice",
            head_sha="h",
            event_sha="h",
            pr_draft=True,
        )
        self.assertFalse(ok)
        self.assertIn("草稿", reason)

    def test_closed_pr_rejected(self) -> None:
        ok, _ = is_approval_event_valid(
            "workflow_dispatch",
            actor="bob",
            actor_is_associate=True,
            author="alice",
            head_sha="h",
            event_sha="h",
            pr_state="closed",
        )
        self.assertFalse(ok)

    def test_valid_associate_release(self) -> None:
        ok, reason = is_approval_event_valid(
            "workflow_dispatch",
            actor="bob",
            actor_is_associate=True,
            author="alice",
            head_sha="sha256",
            event_sha="sha256",
        )
        self.assertTrue(ok)
        self.assertIn("允许", reason)

    def test_empty_event_sha_matches_current(self) -> None:
        ok, _ = is_approval_event_valid(
            "workflow_dispatch",
            actor="bob",
            actor_is_associate=True,
            author="alice",
            head_sha="sha",
            event_sha="",
        )
        self.assertTrue(ok)


class DuplicateRunTest(unittest.TestCase):
    """重复触发跳过。"""

    def test_version_push_with_open_release_pr_skips(self) -> None:
        skip, reason = should_skip_duplicate_run(
            "push",
            "refs/heads/v3.1.16",
            existing_open_release_pr=True,
            is_version_branch_push=True,
        )
        self.assertTrue(skip)
        self.assertIn("跳过", reason)

    def test_version_push_without_release_pr_runs(self) -> None:
        skip, _ = should_skip_duplicate_run(
            "push",
            "refs/heads/v3.1.16",
            existing_open_release_pr=False,
            is_version_branch_push=True,
        )
        self.assertFalse(skip)

    def test_pr_event_never_skipped_by_release_dedup(self) -> None:
        skip, _ = should_skip_duplicate_run(
            "pull_request",
            "refs/pull/1/merge",
            existing_open_release_pr=True,
            is_version_branch_push=True,
        )
        self.assertFalse(skip)


class OutputsTest(unittest.TestCase):
    """GITHUB_OUTPUT 写出。"""

    def test_write_outputs_file(self) -> None:
        import tempfile

        decision = decision_from_classification("full", head_sha="abc")
        with tempfile.NamedTemporaryFile("r+", encoding="utf-8", delete=False) as tmp:
            path = tmp.name
        try:
            write_github_outputs(decision, path)
            text = Path(path).read_text(encoding="utf-8")
            self.assertIn("needs_review_gate=true", text)
            self.assertIn("head_sha=abc", text)
            self.assertIn("run_full=true", text)
        finally:
            Path(path).unlink(missing_ok=True)


class WorkflowGateValidationTest(unittest.TestCase):
    """工作流内放行校验。"""

    def test_fails_when_approvals_api_unavailable(self) -> None:
        """无法确认放行人时必须失败，禁止猜测。"""
        from pr_review_gate import validate_workflow_gate

        ok, reason = validate_workflow_gate(
            repo="EasyKiconverter/EasyKiConverter",
            run_id="1",
            event_actor="alice",
            head_sha="sha1",
            author="alice",
            pr_state="open",
            pr_draft=False,
            token="",
        )
        self.assertFalse(ok)
        self.assertIn("放行人", reason)

    def test_rejects_draft(self) -> None:
        from pr_review_gate import validate_workflow_gate

        ok, reason = validate_workflow_gate(
            repo="EasyKiconverter/EasyKiConverter",
            run_id="1",
            event_actor="bob",
            head_sha="sha1",
            author="alice",
            pr_state="open",
            pr_draft=True,
            token="",
        )
        self.assertFalse(ok)
        self.assertIn("草稿", reason)

    def test_rejects_closed(self) -> None:
        from pr_review_gate import validate_workflow_gate

        ok, _ = validate_workflow_gate(
            repo="EasyKiconverter/EasyKiConverter",
            run_id="1",
            event_actor="bob",
            head_sha="sha1",
            author="alice",
            pr_state="closed",
            pr_draft=False,
            token="",
        )
        self.assertFalse(ok)

    def test_missing_live_pr_rejects(self) -> None:
        """fetch_pr_live 读不到状态或 head 时必须拒绝放行。"""
        from unittest import mock

        import pr_review_gate as gate

        with mock.patch.object(
            gate, "resolve_environment_approver", return_value=("Feng083", "runs-approvals:approved")
        ), mock.patch.object(
            gate, "fetch_pr_live", return_value=("", "", "")
        ):
            ok, reason = gate.validate_workflow_gate(
                repo="EasyKiconverter/EasyKiConverter",
                run_id="1",
                event_actor="Feng083",
                head_sha="a" * 40,
                author="alice",
                pr_state="open",
                pr_draft=False,
                token="t",
                pr_number="307",
            )
        self.assertFalse(ok)
        self.assertIn("无法读取 PR", reason)

    def test_no_token_rejects_gate(self) -> None:
        from pr_review_gate import validate_workflow_gate

        ok, reason = validate_workflow_gate(
            repo="EasyKiconverter/EasyKiConverter",
            run_id="1",
            event_actor="bob",
            head_sha="sha1",
            author="alice",
            pr_state="open",
            pr_draft=False,
            token="",
        )
        self.assertFalse(ok, reason)

    def test_author_self_approval_is_allowed_for_associate(self) -> None:
        """is_approval_event_valid：作者与操作者相同但有权时应放行。"""
        from pr_review_gate import is_approval_event_valid

        ok, reason = is_approval_event_valid(
            event_name="workflow_dispatch",
            actor="alice",
            actor_is_associate=True,
            author="alice",
            head_sha="h1",
            event_sha="h1",
        )
        self.assertTrue(ok, reason)


if __name__ == "__main__":
    unittest.main()
