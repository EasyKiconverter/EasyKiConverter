#!/usr/bin/env python3
"""pr_ci_scheduler 双入口调度回归测试。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "python"))

from pr_ci_scheduler import (  # noqa: E402
    CANCELLED,
    FAILURE,
    QUEUED,
    RUNNING,
    SUCCESS,
    WAITING,
    TaskIdentity,
    build_identity,
    can_control,
    can_request_build,
    decide,
    is_bot_actor,
    parse_comment_command,
)


def _identity(profile_full: bool = True) -> TaskIdentity:
    return build_identity(
        "EasyKiconverter/EasyKiConverter",
        "307",
        "a" * 40,
        "b" * 40,
        profile_full,
        profile_full,
    )


class ParseCommentTest(unittest.TestCase):
    """评论指令解析。"""

    def test_bot_build_alias(self) -> None:
        action, _ = parse_comment_command("bot, build")
        self.assertEqual(action, "build")

    def test_slash_compat(self) -> None:
        self.assertEqual(parse_comment_command("/ci-approved")[0], "build")
        self.assertEqual(parse_comment_command("/ci-status")[0], "status")
        self.assertEqual(parse_comment_command("/ci-retry")[0], "retry")
        self.assertEqual(parse_comment_command("/ci-cancel")[0], "cancel")

    def test_ignores_code_block_and_quotes(self) -> None:
        body = "用法：\n```\nbot, build\n```\n> bot, build\n"
        self.assertEqual(parse_comment_command(body)[0], "")

    def test_ignores_prose(self) -> None:
        self.assertEqual(parse_comment_command("please build this")[0], "")
        self.assertEqual(parse_comment_command("")[0], "")

    def test_bot_actor(self) -> None:
        self.assertTrue(is_bot_actor("github-actions[bot]"))
        self.assertFalse(is_bot_actor("Feng083"))


class PermissionTest(unittest.TestCase):
    """请求与控制权限。"""

    def test_author_may_request_build(self) -> None:
        self.assertTrue(can_request_build("NONE", True))
        self.assertTrue(can_request_build("CONTRIBUTOR", False))

    def test_outsider_cannot_request(self) -> None:
        self.assertFalse(can_request_build("NONE", False))

    def test_retry_cancel_maintainer_only(self) -> None:
        self.assertFalse(can_control("retry", "CONTRIBUTOR", False))
        self.assertTrue(can_control("retry", "MEMBER", False))
        self.assertTrue(can_control("build", "CONTRIBUTOR", False))


class ScheduleTest(unittest.TestCase):
    """统一状态机。"""

    def test_waiting_build_starts(self) -> None:
        d = decide(
            action="build",
            identity=_identity(),
            pr_state="open",
            pr_draft=False,
            existing_state="",
            source="comment",
            requester="Feng083",
            authorized=True,
        )
        self.assertTrue(d.should_run)
        self.assertEqual(d.state, QUEUED)

    def test_manual_and_comment_both_start_when_waiting(self) -> None:
        for src in ("manual", "comment"):
            d = decide(
                action="build",
                identity=_identity(),
                pr_state="open",
                pr_draft=False,
                existing_state=WAITING,
                source=src,
                requester="x",
                authorized=True,
            )
            self.assertTrue(d.should_run, src)

    def test_duplicate_request_is_idempotent(self) -> None:
        for existing in (QUEUED, RUNNING, SUCCESS):
            d = decide(
                action="build",
                identity=_identity(),
                pr_state="open",
                pr_draft=False,
                existing_state=existing,
                source="manual",
                requester="x",
                authorized=True,
            )
            self.assertFalse(d.should_run, existing)
            self.assertEqual(d.state, existing)

    def test_new_commit_invalidates_old_result(self) -> None:
        old = _identity()
        new = TaskIdentity(
            repository=old.repository,
            pr_number=old.pr_number,
            head_sha="c" * 40,
            base_sha=old.base_sha,
            validation_profile=old.validation_profile,
        )
        self.assertNotEqual(old.key(), new.key())

    def test_same_sha_different_pr_isolated(self) -> None:
        a = _identity()
        b = TaskIdentity(
            repository=a.repository,
            pr_number="999",
            head_sha=a.head_sha,
            base_sha=a.base_sha,
            validation_profile=a.validation_profile,
        )
        self.assertNotEqual(a.key(), b.key())

    def test_draft_and_closed_rejected(self) -> None:
        d = decide(
            action="build",
            identity=_identity(),
            pr_state="open",
            pr_draft=True,
            existing_state="",
            source="comment",
            requester="x",
            authorized=True,
        )
        self.assertFalse(d.should_run)
        d2 = decide(
            action="build",
            identity=_identity(),
            pr_state="closed",
            pr_draft=False,
            existing_state="",
            source="comment",
            requester="x",
            authorized=True,
        )
        self.assertFalse(d2.should_run)

    def test_missing_sha_rejected(self) -> None:
        ident = build_identity("r", "1", "", "b" * 40, True, False)
        d = decide(
            action="build",
            identity=ident,
            pr_state="open",
            pr_draft=False,
            existing_state="",
            source="manual",
            requester="x",
            authorized=True,
        )
        self.assertFalse(d.should_run)

    def test_retry_only_after_failure(self) -> None:
        d = decide(
            action="retry",
            identity=_identity(),
            pr_state="open",
            pr_draft=False,
            existing_state=SUCCESS,
            source="comment",
            requester="m",
            authorized=True,
        )
        self.assertFalse(d.should_run)

        d2 = decide(
            action="retry",
            identity=_identity(),
            pr_state="open",
            pr_draft=False,
            existing_state=FAILURE,
            source="comment",
            requester="m",
            authorized=True,
        )
        self.assertTrue(d2.should_run)

    def test_unauthorized_rejected(self) -> None:
        d = decide(
            action="build",
            identity=_identity(),
            pr_state="open",
            pr_draft=False,
            existing_state="",
            source="comment",
            requester="mallory",
            authorized=False,
        )
        self.assertFalse(d.should_run)

    def test_light_profile_no_matrix(self) -> None:
        ident = build_identity("r", "1", "a" * 40, "b" * 40, False, False)
        self.assertEqual(ident.validation_profile, "light")
        d = decide(
            action="build",
            identity=ident,
            pr_state="open",
            pr_draft=False,
            existing_state="",
            source="manual",
            requester="x",
            authorized=True,
        )
        self.assertFalse(d.should_run)
        self.assertEqual(d.state, SUCCESS)

    def test_cancel_sets_cancelled(self) -> None:
        d = decide(
            action="cancel",
            identity=_identity(),
            pr_state="open",
            pr_draft=False,
            existing_state=RUNNING,
            source="comment",
            requester="m",
            authorized=True,
        )
        self.assertEqual(d.state, CANCELLED)
        self.assertFalse(d.should_run)

    def test_bot_comment_contains_marker_and_identity(self) -> None:
        d = decide(
            action="build",
            identity=_identity(),
            pr_state="open",
            pr_draft=False,
            existing_state="",
            source="comment",
            requester="Feng083",
            authorized=True,
        )
        self.assertIn("easykiconverter-ci-status", d.comment_body)
        self.assertIn(_identity().head_sha[:12], d.comment_body)


if __name__ == "__main__":
    unittest.main()
