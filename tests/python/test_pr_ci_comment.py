"""PR 评论指令、权限和并发边界，不依赖网络或真实凭据。"""

from copy import deepcopy
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.python import pr_ci_comment as ci

SHA = "a" * 40
START = "2026-01-01T01:00:00Z"
AFTER = "2026-01-01T01:01:00Z"


class CommentTests(unittest.TestCase):
    def setUp(self):
        self.pr = {"number": 7, "head": {"sha": SHA}, "base": {"ref": "v3.1.16"}, "state": "open", "draft": False}
        self.comment = {"user": {"type": "User", "login": "outsider"}, "body": ci.APPROVE, "id": 35,
                        "created_at": AFTER, "updated_at": AFTER}
        self.event = {"action": "created", "issue": {"number": 7, "pull_request": {"url": "pr"}}, "comment": self.comment}
        self.run = {"id": 123, "run_attempt": 1, "status": "completed", "conclusion": "failure", "head_sha": SHA,
                    "event": "pull_request", "created_at": START, "display_title": f"PR CI #7 @ {SHA}",
                    "html_url": "https://github.com/example/repo/actions/runs/123", "path": ci.WORKFLOW}
        self.job = {"id": 456, "name": ci.GATE, "conclusion": "failure",
                    "steps": [{"name": ci.WAIT_STEP, "conclusion": "failure"}]}
        self.posts = []
        self.permission = "read"
        self.comments = [self.comment]
        mocked = patch.object(ci, "api", side_effect=self.request)
        self.api = mocked.start()
        self.addCleanup(mocked.stop)

    def request(self, path, body=None):
        if body is not None:
            self.posts.append((path, body))
            return {}
        if path == "pulls/7":
            return self.pr
        if path.startswith("actions/runs?"):
            return {"workflow_runs": [deepcopy(self.run)]}
        if path.startswith("actions/runs/123/jobs?"):
            return {"jobs": [self.job], "total_count": 1}
        if path == "actions/runs/123/attempts/1/jobs?per_page=100":
            return {"jobs": self.first}
        if path == "check-runs/456/annotations":
            return [{"message": self.annotation}]
        if path == "actions/runs/123":
            return self.run
        if path == "issues/comments/35":
            return self.comment
        if path.startswith("issues/7/comments?"):
            return self.comments[100:] if path.endswith("page=2") else self.comments[:100]
        if path == "collaborators/outsider/permission":
            return {"permission": self.permission}
        self.fail(path)

    def test_any_user_can_request_only_waiting_job(self):
        ci.dispatch(self.event)
        self.assertEqual(self.posts, [("actions/jobs/456/rerun", {})])
        self.assertTrue(ci.check_request(7, SHA, 123))

    def test_non_commands_never_dispatch(self):
        for body in ("> /ci-approved", " /ci-approved", "/ci-approved now", "/ci-approved\n", "`/ci-approved`",
                     "/CI-APPROVED", "/ci-approved; echo hi"):
            self.assertIsNone(ci.command(dict(self.comment, body=body)))
        self.assertIsNone(ci.command(dict(self.comment, user={"type": "Bot"})))
        self.assertIsNone(ci.command(dict(self.comment, updated_at="later")))
        ci.dispatch(dict(self.event, action="edited"))
        ci.dispatch(dict(self.event, issue={"number": 7}))
        self.api.assert_not_called()

    def test_stale_and_same_second_do_not_authorize(self):
        for stamp in (START, "2025-12-31T00:00:00Z"):
            self.comment.update(created_at=stamp, updated_at=stamp)
            ci.dispatch(self.event)
            self.assertFalse(ci.check_request(7, SHA, 123))
        self.assertFalse(self.posts)

    def test_duplicate_cannot_restart_success_failed_build_or_cancelled_run(self):
        self.job.update(conclusion="success")
        for conclusion in ("success", "cancelled", "failure"):
            self.run.update(conclusion=conclusion)
            ci.dispatch(self.event)
        self.run.update(status="in_progress", conclusion=None)
        ci.dispatch(self.event)
        self.assertFalse(self.posts)

    def test_wrong_pr_workflow_or_sha(self):
        for fields in ({"display_title": "PR CI #8 @ " + SHA}, {"head_sha": "b" * 40},
                       {"path": ".github/workflows/release.yml"}, {"event": "push"}):
            self.assertFalse(ci.matches(dict(self.run, **fields), 7, SHA))
        for fields in ({"draft": True}, {"state": "closed"}, {"head": {"sha": "b" * 40}}):
            with patch.dict(self.pr, fields):
                ci.dispatch(self.event)
        self.assertFalse(self.posts)

    def test_synchronize_during_dispatch(self):
        with patch.object(ci, "live_head", side_effect=[SHA, "b" * 40]):
            ci.dispatch(self.event)
        self.assertFalse(self.posts)

    def test_status_never_issues_rerun(self):
        self.comment["body"] = "/ci-status"
        ci.dispatch(self.event)
        self.assertEqual(len(self.posts), 1)
        self.assertEqual(self.posts[0][0], "issues/7/comments")
        self.assertIn("等待", self.posts[0][1]["body"])

    def test_write_permission_required_for_retry_and_cancel(self):
        self.job["conclusion"] = "success"
        for cmd, status, conclusion, route in (("/ci-retry", "completed", "failure", "rerun-failed-jobs"),
                                              ("/ci-cancel", "in_progress", None, "cancel")):
            self.run.update(status=status, conclusion=conclusion)
            self.comment["body"] = cmd
            self.permission = "read"
            ci.dispatch(self.event)
            self.assertFalse(self.posts)
            self.permission = "write"
            ci.dispatch(self.event)
            self.assertEqual(self.posts.pop(), ("actions/runs/123/" + route, {}))

    def test_comments_are_paginated(self):
        self.comments = [dict(self.comment, body="no")] * 100 + [self.comment]
        self.assertTrue(ci.check_request(7, SHA, 123))

    def test_missing_command_marks_waiting(self):
        self.comments = []
        with tempfile.TemporaryDirectory() as tmp:
            event, output = Path(tmp) / "event", Path(tmp) / "output"
            event.write_text(json.dumps({"pull_request": self.pr}), encoding="utf-8")
            with patch.dict(os.environ, GITHUB_EVENT_PATH=str(event), GITHUB_OUTPUT=str(output),
                            GITHUB_EVENT_NAME="pull_request", GITHUB_RUN_ID="123"):
                ci.main()
            self.assertEqual(output.read_text().strip(), "waiting=true")
        self.assertFalse(self.posts)

    def test_listener_only_uses_trusted_code(self):
        workflows = Path(__file__).resolve().parents[2] / ".github/workflows"
        listener = (workflows / "pr-ci-comment.yml").read_text(encoding="utf-8")
        self.assertIn("ref: ${{ github.sha }}", listener)
        self.assertNotIn("pull_request.head", listener)
        self.assertNotIn("secrets.", listener)
        pr = (workflows / "pr-ci.yml").read_text(encoding="utf-8")
        self.assertIn("name: " + ci.WAIT_STEP, pr)
        self.assertIn("name: '" + ci.GATE + "'", pr)
        self.assertNotIn("actions: write", pr)
        self.assertNotIn("secrets: inherit", pr)
        self.assertEqual(pr.count("needs.review-gate.result == 'success'"), 2)
        self.assertIn("group: pr-ci-${{ github.event.pull_request.number }}\n", pr)

    def test_retry_only_capacity_and_only_once_after_wait(self):
        self.first = [deepcopy(self.job)]
        self.job.update(name="Build / Build macOS", conclusion="cancelled")
        self.annotation = "The job was not acquired by Runner of type hosted even after multiple attempts"
        self.run.update(run_attempt=2)
        ci.retry_capacity(self.run)
        self.assertEqual(self.posts.pop(), ("actions/runs/123/rerun-failed-jobs", {}))
        self.run.update(run_attempt=3)
        ci.retry_capacity(self.run)
        self.run.update(run_attempt=2)
        self.first = []
        ci.retry_capacity(self.run)
        self.assertFalse(self.posts)

    def test_no_retry_for_user_cancel_or_code_failure(self):
        self.job.update(name="Test / Linux", conclusion="cancelled")
        self.annotation = "The operation was cancelled"
        ci.retry_capacity(self.run)
        self.job.update(conclusion="failure")
        ci.retry_capacity(self.run)
        self.assertFalse(self.posts)

    def test_retry_ignores_pr_changed_even_with_same_number(self):
        self.run.update(head_sha="b" * 40)
        ci.retry_capacity(self.run)
        self.api.assert_not_called()

    def test_early_comment_waits_for_gate(self):
        self.run.update(status="in_progress", conclusion=None)
        def finish(_):
            self.run.update(status="completed", conclusion="failure")
        with patch.object(ci.time, "sleep", side_effect=finish):
            ci.dispatch(self.event)
        self.assertEqual(self.posts, [("actions/jobs/456/rerun", {})])

    def test_comment_edited_during_dispatch(self):
        with patch.object(ci, "waiting_job", return_value=456):
            event = deepcopy(self.event)
            self.comment["body"] = "撤回"
            ci.dispatch(event)
        self.assertFalse(self.posts)

    def test_gate_never_releases_when_fast_checks_fail(self):
        from tools.python import pr_review_gate
        with tempfile.TemporaryDirectory() as tmp:
            event = Path(tmp) / "event"
            event.write_text(json.dumps({"pull_request": self.pr}), encoding="utf-8")
            with patch.dict(os.environ, GITHUB_EVENT_PATH=str(event), GITHUB_EVENT_NAME="pull_request",
                            GITHUB_RUN_ID="123", GITHUB_REPOSITORY="owner/repo", GH_TOKEN="mock"), \
                    patch.object(pr_review_gate, "require_fast_checks_pass", return_value=(False, "快速检查失败")):
                with self.assertRaisesRegex(RuntimeError, "快速检查失败"):
                    ci.main()
        self.assertFalse(self.posts)

    def test_recheck_after_fast_checks(self):
        from tools.python import pr_review_gate
        with tempfile.TemporaryDirectory() as tmp:
            event = Path(tmp) / "event"
            event.write_text(json.dumps({"pull_request": self.pr}), encoding="utf-8")
            with patch.dict(os.environ, GITHUB_EVENT_PATH=str(event), GITHUB_EVENT_NAME="pull_request",
                            GITHUB_RUN_ID="123", GITHUB_REPOSITORY="owner/repo", GH_TOKEN="mock"), \
                    patch.object(pr_review_gate, "require_fast_checks_pass", return_value=(True, "ok")):
                ci.main()
                with patch.object(ci, "check_request", side_effect=[True, False]):
                    with self.assertRaisesRegex(RuntimeError, "撤回"):
                        ci.main()
        self.assertFalse(self.posts)


class ManualDispatchTest(unittest.TestCase):
    """手动入口与评论共用任务身份。"""

    def test_manual_dispatch_build_reruns_waiting_job(self) -> None:
        from unittest import mock

        run = {
            "id": 42,
            "run_attempt": 1,
            "event": "pull_request",
            "path": ci.WORKFLOW,
            "head_sha": "a" * 40,
            "display_title": "PR CI #7 @ " + "a" * 40,
            "created_at": "2025-01-01T00:00:00Z",
            "status": "completed",
            "conclusion": "failure",
            "html_url": "h",
        }
        with mock.patch.object(ci, "live_head", return_value="a" * 40), mock.patch.object(
            ci, "latest", return_value=run
        ), mock.patch.object(
            ci,
            "waiting_job",
            return_value=99,
        ), mock.patch.object(ci, "api", return_value={}) as api_mock:
            result = ci.manual_dispatch("7", "build", "Feng083")
        api_mock.assert_any_call("actions/jobs/99/rerun", {})
        self.assertEqual(result["status"], "Accepted")

    def test_manual_dispatch_missing_run_not_found(self) -> None:
        from unittest import mock

        with mock.patch.object(ci, "live_head", return_value="a" * 40), mock.patch.object(
            ci, "latest", return_value=None
        ), mock.patch.object(ci, "api") as api_mock:
            result = ci.manual_dispatch("7", "build", "x")
        self.assertEqual(result["status"], "Not found")
        api_mock.assert_not_called()

    def test_manual_dispatch_already_verified(self) -> None:
        from unittest import mock

        run = {"id": 1, "run_attempt": 1, "status": "completed", "conclusion": "success",
               "head_sha": "a" * 40, "event": "pull_request", "created_at": "t",
               "display_title": "PR CI #7", "html_url": "u", "path": ci.WORKFLOW}
        with mock.patch.object(ci, "live_head", return_value="a" * 40), mock.patch.object(
            ci, "latest", return_value=run
        ):
            result = ci.manual_dispatch("7", "build", "x")
        self.assertEqual(result["status"], "Already verified")

    def test_manual_dispatch_cancel_denied_without_permission(self) -> None:
        from unittest import mock

        with mock.patch.object(ci, "live_head", return_value="a" * 40), mock.patch.object(
            ci, "api", return_value={"permission": "read"}
        ) as api_mock:
            result = ci.manual_dispatch("7", "cancel", "outsider")
        self.assertEqual(result["status"], "Denied")

    def test_manual_status_no_pr_comment(self) -> None:
        from unittest import mock

        run = {"id": 1, "run_attempt": 1, "status": "in_progress", "conclusion": None,
               "head_sha": "a" * 40, "event": "pull_request", "created_at": "t",
               "display_title": "PR CI #7", "html_url": "u", "path": ci.WORKFLOW}
        with mock.patch.object(ci, "live_head", return_value="a" * 40), mock.patch.object(
            ci, "latest", return_value=run
        ), mock.patch.object(ci, "api") as api_mock:
            result = ci.manual_dispatch("7", "status", "x")
        self.assertIn(result["status"], ("Already running", "Already verified"))
        api_mock.assert_not_called()
