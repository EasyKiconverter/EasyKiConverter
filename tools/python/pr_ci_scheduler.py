#!/usr/bin/env python3
"""PR CI 统一调度器。

将 CI 执行请求（手动 workflow_dispatch / PR 评论）归一到同一调度决策：
任务身份、权限、幂等、状态机与机器人反馈文本。纯离线逻辑可测。
"""

from __future__ import annotations

import argparse
import json
import re
from dataclasses import asdict, dataclass
from pathlib import Path

# 任务状态机
WAITING = "waiting"
QUEUED = "queued"
RUNNING = "running"
SUCCESS = "success"
FAILURE = "failure"
CANCELLED = "cancelled"
STALE = "stale"

# 评论指令（Flathub 风格 + 兼容指令）
COMMENT_COMMANDS = {
    "bot, build": "build",
    "bot, status": "status",
    "bot, retry": "retry",
    "bot, cancel": "cancel",
    "/ci-approved": "build",
    "/ci-status": "status",
    "/ci-retry": "retry",
    "/ci-cancel": "cancel",
}

# 可重复请求的操作 / 仅维护者操作
MAINTAINER_ONLY_ACTIONS = frozenset({"retry", "cancel"})

# 任务身份用的验证画像
VALIDATION_PROFILES = frozenset({"full", "partial", "light"})

# 组合身份：repo + PR + head + base + profile
IDENTITY_FIELDS = ("repository", "pr_number", "head_sha", "base_sha", "validation_profile")


@dataclass(frozen=True)
class TaskIdentity:
    """一次完整验证任务的组合身份。"""

    repository: str
    pr_number: str
    head_sha: str
    base_sha: str
    validation_profile: str

    def key(self) -> str:
        """稳定去重键。"""
        return "|".join(
            [
                self.repository,
                str(self.pr_number),
                self.head_sha,
                self.base_sha,
                self.validation_profile,
            ]
        )


@dataclass(frozen=True)
class ScheduleDecision:
    """调度决策结果。"""

    action: str
    """build/status/retry/cancel 或 reject。"""

    should_run: bool
    """是否启动跨平台验证。"""

    state: str
    """任务状态机状态。"""

    reason: str
    """人类可读原因。"""

    identity_key: str
    """任务身份键。"""

    source: str
    """manual / comment / pull_request。"""

    comment_body: str
    """机器人反馈 Markdown。"""


def parse_comment_command(body: str) -> tuple[str, str]:
    """解析 PR 评论中的 CI 指令。

    忽略代码块、引用与说明文字；仅接受独占一行的指令。

    Args:
        body: 评论正文。

    Returns:
        (action, 余下参数串)；无指令时 action 为空串。
    """
    if not body:
        return "", ""
    in_fence = False
    for raw in body.splitlines():
        stripped = raw.strip()
        if stripped.startswith("```") or stripped.startswith("~~~"):
            in_fence = not in_fence
            continue
        if in_fence or stripped.startswith(">"):
            continue
        # 归一化空白
        line = re.sub(r"\s+", " ", stripped.strip("`").strip())
        lowered = line.lower()
        for cmd, action in COMMENT_COMMANDS.items():
            if lowered == cmd or lowered.startswith(cmd + " "):
                rest = line[len(cmd) :].strip()
                return action, rest
    return "", ""


def is_bot_actor(login: str) -> bool:
    """是否为机器人账号（避免循环触发）。"""
    if not login:
        return True
    lowered = login.lower()
    return lowered.endswith("[bot]") or lowered == "github-actions"


def can_request_build(author_association: str, is_author: bool) -> bool:
    """是否允许请求只读 CI 执行。

    PR 作者、贡献者、维护者均可请求；不区分是否作者本人。
    """
    assoc = (author_association or "").upper()
    return is_author or assoc in {"OWNER", "MEMBER", "COLLABORATOR", "CONTRIBUTOR"}


def can_control(action: str, author_association: str, is_maintainer: bool) -> bool:
    """重试/取消等控制操作权限。"""
    if action not in MAINTAINER_ONLY_ACTIONS:
        return True
    assoc = (author_association or "").upper()
    return is_maintainer or assoc in {"OWNER", "MEMBER", "COLLABORATOR"}


def build_identity(
    repository: str,
    pr_number: str,
    head_sha: str,
    base_sha: str,
    run_full: bool,
    run_ui: bool,
) -> TaskIdentity:
    """根据分类结果构造任务身份。

    Args:
        repository: owner/name。
        pr_number: PR 编号。
        head_sha: PR head SHA（必须来自 API）。
        base_sha: PR base SHA（必须来自 API）。
        run_full: 是否需要完整构建。
        run_ui: 是否需要 UI 验证。

    Returns:
        TaskIdentity。
    """
    if run_full and run_ui:
        profile = "full"
    elif run_full or run_ui:
        profile = "partial"
    else:
        profile = "light"
    return TaskIdentity(
        repository=repository,
        pr_number=str(pr_number),
        head_sha=head_sha or "",
        base_sha=base_sha or "",
        validation_profile=profile,
    )


def decide(
    action: str,
    identity: TaskIdentity,
    pr_state: str,
    pr_draft: bool,
    existing_state: str,
    source: str,
    requester: str,
    authorized: bool,
    run_id: str = "",
) -> ScheduleDecision:
    """统一调度状态机。

    Args:
        action: build/status/retry/cancel。
        identity: 任务身份。
        pr_state: PR 状态。
        pr_draft: 是否草稿。
        existing_state: 同身份任务当前状态（空=waiting）。
        source: manual/comment。
        requester: 请求者登录名。
        authorized: 是否有权执行该操作。
        run_id: 已有关联运行 id。

    Returns:
        ScheduleDecision。
    """
    key = identity.key()
    draft = bool(pr_draft)
    state = existing_state or WAITING

    def _reject(reason: str, s: str = state) -> ScheduleDecision:
        return ScheduleDecision(
            action="reject",
            should_run=False,
            state=s,
            reason=reason,
            identity_key=key,
            source=source,
            comment_body=f"### EasyKiConverter CI\n\n**Status:** {s}\n\n{reason}\n",
        )

    def _comment_block(header: str, rows: str = "") -> str:
        return (
            f"<!-- easykiconverter-ci-status -->\n"
            f"### EasyKiConverter CI\n\n"
            f"**Status:** {header}\n\n"
            f"**Commit:** `{identity.head_sha[:12]}`\n\n"
            f"**Request:** {source} from `{requester}`\n\n"
            f"**Profile:** `{identity.validation_profile}`\n\n"
            f"**Identity:** `{key}`\n\n"
            f"{rows}"
            f"\n\nCI execution does not constitute approval to merge or release.\n"
        )

    if pr_state != "open":
        return _reject(f"PR 状态为 {pr_state}，拒绝执行", STALE if pr_state != "open" else state)
    if draft:
        return _reject("草稿 PR 请先 Ready for Review", WAITING)
    if not identity.head_sha or not identity.base_sha:
        return _reject("缺少 head/base SHA，拒绝执行", STALE)
    if not authorized:
        return _reject(f"{requester} 无权执行 {action}", state)

    if action == "status":
        return ScheduleDecision(
            action="status",
            should_run=False,
            state=state,
            reason=f"当前状态 {state}",
            identity_key=key,
            source=source,
            comment_body=_comment_block(
                state.upper(),
                f"**Linked run:** `{run_id or 'none'}`\n\n"
                + "Use `bot, build` / `/ci-approved` to request CI.\n",
            ),
        )

    if action == "cancel":
        if state in (SUCCESS,):
            return _reject("已成功完成，无需取消", state)
        return ScheduleDecision(
            action="cancel",
            should_run=False,
            state=CANCELLED,
            reason=f"{requester} 请求取消",
            identity_key=key,
            source=source,
            comment_body=_comment_block("CANCELLED", "取消后需重新 `bot, build`。\n"),
        )

    # build / retry
    if action == "retry" and state not in (FAILURE, CANCELLED, STALE):
        return ScheduleDecision(
            action="status",
            should_run=False,
            state=state,
            reason=f"状态为 {state}，无需重试",
            identity_key=key,
            source=source,
            comment_body=_comment_block(state.upper(), "无需 retry。\n"),
        )

    # 幂等：已有成功/排队/运行中的同身份任务
    if state == SUCCESS and action == "build":
        return ScheduleDecision(
            action="status",
            should_run=False,
            state=SUCCESS,
            reason="同身份验证已成功，不重复启动",
            identity_key=key,
            source=source,
            comment_body=_comment_block("SUCCESS", f"已有运行 `{run_id or ''}`。\n"),
        )
    if state in (QUEUED, RUNNING) and action == "build":
        return ScheduleDecision(
            action="status",
            should_run=False,
            state=state,
            reason="同身份验证进行中，不重复启动",
            identity_key=key,
            source=source,
            comment_body=_comment_block(state.upper(), f"已有运行 `{run_id or ''}`。\n"),
        )

    if identity.validation_profile == "light":
        return ScheduleDecision(
            action="status",
            should_run=False,
            state=SUCCESS,
            reason="轻量变更无需跨平台矩阵",
            identity_key=key,
            source=source,
            comment_body=_comment_block("SUCCESS", "轻量验证由快速检查覆盖。\n"),
        )

    return ScheduleDecision(
        action=action,
        should_run=True,
        state=QUEUED,
        reason="已接受 CI 执行请求",
        identity_key=key,
        source=source,
        comment_body=_comment_block(
            "QUEUED",
            "| Platform | Build | Test |\n| --- | --- | --- |\n"
            "| Linux x64 | Queued | Queued |\n"
            "| Linux ARM64 | Queued | Queued |\n"
            "| Windows x64 | Queued | Queued |\n"
            "| Windows ARM64 | Queued | Queued |\n"
            "| macOS ARM64 | Queued | Queued |\n"
            "| macOS Intel | Queued | Queued |\n",
        ),
    )


def write_outputs(decision: ScheduleDecision, output_path: str | None) -> dict[str, str]:
    """写入 GITHUB_OUTPUT。"""
    outputs = {
        "action": decision.action,
        "should_run": "true" if decision.should_run else "false",
        "state": decision.state,
        "reason": decision.reason,
        "identity_key": decision.identity_key,
        "source": decision.source,
        "comment_body": decision.comment_body.replace("\n", "%0A"),
    }
    if output_path:
        with Path(output_path).open("a", encoding="utf-8") as handle:
            for key, value in outputs.items():
                handle.write(f"{key}={value}\n")
    return outputs


def main() -> int:
    """命令行入口。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--action", default="", help="build/status/retry/cancel")
    parser.add_argument("--parse-comment", default="", help="解析评论正文中的指令")
    parser.add_argument("--repository", default="")
    parser.add_argument("--pr-number", default="")
    parser.add_argument("--head-sha", default="")
    parser.add_argument("--base-sha", default="")
    parser.add_argument("--run-full", action="store_true")
    parser.add_argument("--run-ui", action="store_true")
    parser.add_argument("--pr-state", default="open")
    parser.add_argument("--pr-draft", action="store_true")
    parser.add_argument("--existing-state", default="")
    parser.add_argument("--source", default="manual")
    parser.add_argument("--requester", default="")
    parser.add_argument("--authorized", action="store_true")
    parser.add_argument("--run-id", default="")
    parser.add_argument("--author-association", default="")
    parser.add_argument("--is-author", action="store_true")
    parser.add_argument("--is-maintainer", action="store_true")
    parser.add_argument("--github-output", default="")
    parser.add_argument("--emit-json", action="store_true")
    args = parser.parse_args()

    action = args.action
    if args.parse_comment:
        if is_bot_actor(args.requester):
            parsed, _ = "ignore", ""
        else:
            parsed, _rest = parse_comment_command(args.parse_comment)
        if parsed == "ignore":
            print("action=")
            print("should_run=false")
            return 0
        action = parsed or args.action

    identity = build_identity(
        args.repository,
        args.pr_number,
        args.head_sha,
        args.base_sha,
        args.run_full,
        args.run_ui,
    )

    if not action:
        print("action=")
        print("should_run=false")
        print("reason=无有效指令")
        return 0

    authorized = args.authorized
    if args.source == "comment":
        if action == "build":
            authorized = can_request_build(args.author_association, args.is_author)
        elif action in MAINTAINER_ONLY_ACTIONS:
            authorized = can_control(action, args.author_association, args.is_maintainer)

    decision = decide(
        action=action,
        identity=identity,
        pr_state=args.pr_state,
        pr_draft=args.pr_draft,
        existing_state=args.existing_state,
        source=args.source,
        requester=args.requester,
        authorized=authorized,
        run_id=args.run_id,
    )
    write_outputs(decision, args.github_output)
    if args.emit_json:
        print(json.dumps(asdict(decision), ensure_ascii=False))
    else:
        print(f"action={decision.action}")
        print(f"should_run={str(decision.should_run).lower()}")
        print(f"state={decision.state}")
        print(f"reason={decision.reason}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
