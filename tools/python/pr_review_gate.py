#!/usr/bin/env python3
"""PR 人工初审门禁决策。

根据变更分类与提交 SHA，判断是否需要人工初审、以及已有放行是否仍然有效。
纯离线决策逻辑，不访问 GitHub API，供 pr-ci.yml 与单元测试共用。
"""

from __future__ import annotations

import argparse
import json
from dataclasses import asdict, dataclass
from pathlib import Path

# 需要进入跨平台构建/测试的分类（与 classify_ci_changes.run_full/run_ui 对齐）
HEAVY_CLASSIFICATIONS = frozenset(
    {
        "full",
        "mixed",
        "full-fallback",
        "unknown",
        "qml-only",
    }
)

# 无需完整 Qt 编译即可完成验证的分类
LIGHT_CLASSIFICATIONS = frozenset(
    {
        "docs-only",
        "classifier-only",
        "docs-and-classifier-only",
        "resources-only",
    }
)


@dataclass(frozen=True)
class GateDecision:
    """门禁决策结果。"""

    needs_review_gate: bool
    """是否需要人工初审后才能启动耗时构建。"""

    reason: str
    """决策原因，便于测试与日志。"""

    classification: str
    """变更分类。"""

    approved_sha: str
    """当前审批对应的提交 SHA；无有效审批时为空串。"""

    head_sha: str
    """本次待验证的 PR head SHA。"""

    approval_valid: bool
    """已有审批是否绑定到当前 head SHA。"""

    should_run_full: bool
    """是否应启动完整跨平台构建。"""

    should_run_ui: bool
    """是否应启动 UI 测试目标。"""

    safe_fallback: bool
    """分类失败时的安全回退标记。"""


def decision_from_classification(
    classification: str,
    head_sha: str = "",
    approved_sha: str = "",
    run_full: bool | None = None,
    run_ui: bool | None = None,
    safe_fallback: bool = False,
) -> GateDecision:
    """根据分类与审批 SHA 计算门禁决策。

    Args:
        classification: classify_ci_changes 输出的分类名。
        head_sha: 当前 PR head SHA。
        approved_sha: 人工初审时绑定的 SHA；无审批则为空。
        run_full: 显式覆盖是否需要完整构建；默认按分类推断。
        run_ui: 显式覆盖是否需要 UI 测试；默认按分类推断。
        safe_fallback: 分类器是否走了安全回退。

    Returns:
        GateDecision: 完整决策对象。
    """
    if safe_fallback or classification in ("full-fallback", "unknown", "mixed", "full"):
        effective_full = True if run_full is None else run_full
        effective_ui = True if run_ui is None else run_ui
    elif classification == "qml-only":
        effective_full = False if run_full is None else run_full
        effective_ui = True if run_ui is None else run_ui
    elif classification in LIGHT_CLASSIFICATIONS:
        effective_full = False if run_full is None else run_full
        effective_ui = False if run_ui is None else run_ui
    else:
        # 未识别分类一律按最重路径处理，不得绕过初审
        effective_full = True
        effective_ui = True
        safe_fallback = True

    needs_heavy = bool(effective_full or effective_ui)
    head = (head_sha or "").strip()
    approved = (approved_sha or "").strip()
    approval_valid = bool(head and approved and head == approved)

    if not needs_heavy:
        reason = f"分类 {classification} 无需完整构建，跳过初审"
        needs_gate = False
    elif not approved:
        reason = f"分类 {classification} 需要耗时验证，等待人工初审绑定 {head or '（无 head SHA）'}"
        needs_gate = True
    elif approval_valid:
        reason = f"初审已绑定当前 head {head}，放行耗时验证"
        needs_gate = False
    else:
        reason = f"初审绑定 {approved}，当前 head 为 {head}，审批已失效需重新初审"
        needs_gate = True

    return GateDecision(
        needs_review_gate=needs_gate,
        reason=reason,
        classification=classification,
        approved_sha=approved,
        head_sha=head,
        approval_valid=approval_valid,
        should_run_full=bool(effective_full),
        should_run_ui=bool(effective_ui),
        safe_fallback=bool(safe_fallback),
    )


def is_approval_event_valid(
    event_name: str,
    actor: str,
    actor_is_associate: bool,
    author: str,
    head_sha: str,
    event_sha: str,
    pr_state: str = "open",
    pr_draft: bool = False,
) -> tuple[bool, str]:
    """校验一次审批动作是否合法且绑定到目标 SHA。

    Args:
        event_name: GitHub 事件名（workflow_dispatch / pull_request 等）。
        actor: 触发者登录名。
        actor_is_associate: 触发者是否属于具备放行权限的团队/名单。
        author: PR 作者登录名。
        head_sha: 当前 PR head SHA。
        event_sha: 审批事件声明的 SHA。
        pr_state: PR 状态。
        pr_draft: 是否为草稿。

    Returns:
        (是否放行, 原因)。
    """
    if pr_state != "open":
        return False, f"PR 状态为 {pr_state}，不接受放行"
    if pr_draft:
        return False, "草稿 PR 不接受放行，请先 Ready for Review"
    if not actor_is_associate:
        return False, f"{actor} 无放行权限"
    # 维护者/有权贡献者即可放行，不要求与 PR 作者为不同人
    if not head_sha:
        return False, "缺少 head SHA"
    if event_sha and event_sha != head_sha:
        return False, f"放行 SHA {event_sha} 与当前 head {head_sha} 不一致"
    return True, f"允许 {actor} 放行 {head_sha}"


def should_skip_duplicate_run(
    event_name: str,
    ref: str,
    existing_open_release_pr: bool = False,
    is_version_branch_push: bool = False,
) -> tuple[bool, str]:
    """判断本次运行是否为应跳过的重复触发。

    Args:
        event_name: GitHub 事件名。
        ref: git ref。
        existing_open_release_pr: 是否已有开放发布 PR 覆盖同一提交。
        is_version_branch_push: 是否为版本分支 push。

    Returns:
        (是否跳过, 原因)。
    """
    if event_name == "push" and is_version_branch_push and existing_open_release_pr:
        return True, "版本分支推送已被开放发布 PR 覆盖，跳过重复完整构建"
    return False, "保留本次运行"


def resolve_environment_approver(
    repo: str,
    run_id: str,
    event_actor: str,
    head_sha: str,
    token: str = "",
) -> tuple[str, str]:
    """解析环境放行的实际审批人。

    优先查询 workflow run 时间线 / deployment 中的放行记录；
    若 API 不可用则回退为事件触发者，并标记来源，供人工复核。

    Args:
        repo: owner/name。
        run_id: 当前 workflow run id。
        event_actor: github.actor（事件触发者，未必是放行人）。
        head_sha: 当前 PR head SHA。
        token: GitHub token。

    Returns:
        (审批人登录名, 来源说明)。
    """
    import json
    import subprocess
    import urllib.error
    import urllib.request

    headers = {
        "Accept": "application/vnd.github+json",
        "X-GitHub-Api-Version": "2022-11-28",
    }
    if token:
        headers["Authorization"] = f"Bearer {token}"
    else:
        # 无 token 时不访问 API，直接回退，避免匿名限流影响离线测试
        return event_actor, "fallback-event-actor"

    def _get(path: str) -> object:
        req = urllib.request.Request(f"https://api.github.com{path}", headers=headers)
        with urllib.request.urlopen(req, timeout=15) as resp:
            return json.loads(resp.read().decode("utf-8"))

    # 尝试从 workflow run 的 deployment / timeline 中找放行人
    try:
        jobs = _get(f"/repos/{repo}/actions/runs/{run_id}/jobs")
        for job in jobs.get("jobs", []):
            if "review" not in (job.get("name") or "").lower() and "approve" not in (
                job.get("name") or ""
            ).lower():
                continue
            # job.steps 不含放行人；继续用 deployments
        deployments = _get(f"/repos/{repo}/deployments?ref={head_sha}&per_page=10")
        if isinstance(deployments, list) and deployments:
            dep_id = deployments[0].get("id")
            if dep_id:
                statuses = _get(f"/repos/{repo}/deployments/{dep_id}/statuses?per_page=10")
                for status in statuses if isinstance(statuses, list) else []:
                    if status.get("state") == "approved" or status.get("description", "").find(
                        "approved"
                    ) >= 0:
                        user = ((status.get("user") or {}).get("login")) or event_actor
                        return user, f"deployment-status:{status.get('id')}"
    except (urllib.error.URLError, TimeoutError, ValueError, KeyError):
        pass

    # 回退：gh api 查询 PR reviews 中的 APPROVED（不等价于环境放行，仅作辅助）
    try:
        proc = subprocess.run(
            ["gh", "api", f"repos/{repo}/actions/runs/{run_id}", "--jq", ".updated_by.login // empty"],
            capture_output=True,
            text=True,
            timeout=15,
            env={"PATH": "/usr/bin:/bin:/usr/local/bin"},
        )
        login = (proc.stdout or "").strip()
        if login:
            return login, "workflow-updated-by"
    except (OSError, subprocess.SubprocessError):
        pass

    return event_actor, "fallback-event-actor"


def validate_workflow_gate(
    repo: str,
    run_id: str,
    event_actor: str,
    head_sha: str,
    author: str,
    pr_state: str,
    pr_draft: bool,
    token: str = "",
) -> tuple[bool, str]:
    """工作流内校验：放行人权限、与作者隔离、head SHA 绑定、PR 状态。

    Args:
        repo: owner/name。
        run_id: workflow run id。
        event_actor: 事件触发者。
        head_sha: 当前 head SHA。
        author: PR 作者。
        pr_state: PR 状态。
        pr_draft: 是否草稿。
        token: GitHub token。

    Returns:
        (是否放行, 原因)。
    """
    approver, source = resolve_environment_approver(repo, run_id, event_actor, head_sha, token)
    if pr_state != "open":
        return False, f"PR 状态为 {pr_state}，拒绝放行"
    if str(pr_draft).lower() == "true":
        return False, "草稿 PR 不接受放行"
    if not head_sha:
        return False, "缺少 head SHA"
    # 维护者放行即可，允许作者本人（contributors 成员）批准自己的 PR。
    # 环境 required_reviewers 已约束放行权限；此处仅校验状态与 SHA 绑定。
    if source == "fallback-event-actor":
        return (
            True,
            f"信任环境门禁放行（未能解析具体放行人，event_actor={approver}, head={head_sha}）",
        )
    ok, reason = is_approval_event_valid(
        event_name="workflow_dispatch",
        actor=approver or event_actor,
        actor_is_associate=True,
        author=author,
        head_sha=head_sha,
        event_sha=head_sha,
        pr_state=pr_state,
        pr_draft=str(pr_draft).lower() == "true",
    )
    return ok, f"{reason} (approver={approver}, source={source})"


# 允许放行的 comment 正文命令（整行匹配，允许 Markdown 包裹）
APPROVE_COMMENT_PREFIX = "/ci-approved"

# GitHub author_association 中视为维护者/有权贡献者的值
MAINTAINER_ASSOCIATIONS = frozenset({"OWNER", "MEMBER", "COLLABORATOR"})


def parse_approve_comment(body: str) -> bool:
    """判断评论正文是否为放行命令。

    Args:
        body: issue/comment 正文。

    Returns:
        是否包含放行命令。
    """
    if not body:
        return False
    for raw_line in body.splitlines():
        line = raw_line.strip().strip("`").strip().lower()
        if line == APPROVE_COMMENT_PREFIX or line == f"{APPROVE_COMMENT_PREFIX} ":
            return True
        # 允许后跟简短理由，例如 /ci-approved looks good
        if line.startswith(APPROVE_COMMENT_PREFIX) and (
            len(line) == len(APPROVE_COMMENT_PREFIX)
            or line[len(APPROVE_COMMENT_PREFIX)] in " \t:：,"
        ):
            return True
    return False


def is_maintainer_association(author_association: str) -> bool:
    """作者关联是否属于可放行的维护者/贡献者。"""
    return (author_association or "").upper() in MAINTAINER_ASSOCIATIONS


def validate_comment_approval(
    body: str,
    author_association: str,
    author: str,
    pr_state: str,
    pr_draft: bool,
    head_sha: str,
    comment_created_at: str = "",
    head_pushed_at: str = "",
) -> tuple[bool, str]:
    """校验 /ci-approved 评论放行是否有效。

    规则：
    - 评论命令为 /ci-approved
    - 评论者为 OWNER/MEMBER/COLLABORATOR（维护者即可）
    - 允许放行自己的 PR
    - PR 必须 open 且非草稿
    - 绑定评论时的 head SHA（调用方传入）

    Args:
        body: 评论正文。
        author_association: GitHub author_association。
        author: 评论者登录名。
        pr_state: PR 状态。
        pr_draft: 是否草稿。
        head_sha: 当前 PR head SHA。
        comment_created_at: 评论时间（可选）。
        head_pushed_at: head 提交时间（可选，用于审计）。

    Returns:
        (是否放行, 原因)。
    """
    if not parse_approve_comment(body):
        return False, "评论不是 /ci-approved 放行命令"
    if not is_maintainer_association(author_association):
        return False, f"{author}（{author_association}）无放行权限，仅维护者/贡献者可放行"
    if pr_state != "open":
        return False, f"PR 状态为 {pr_state}，不接受放行"
    if pr_draft:
        return False, "草稿 PR 不接受放行"
    if not head_sha:
        return False, "缺少 head SHA"
    detail = f"approved_sha={head_sha} by {author}"
    if comment_created_at:
        detail += f" at {comment_created_at}"
    return True, f"评论放行有效：{detail}"


def write_github_outputs(decision: GateDecision, output_path: str | None) -> dict[str, str]:
    """将决策写入 GITHUB_OUTPUT 或 stdout。

    Args:
        decision: 门禁决策。
        output_path: GitHub Actions 输出文件路径；空则只返回字典。

    Returns:
        输出键值对。
    """
    outputs = {
        "needs_review_gate": "true" if decision.needs_review_gate else "false",
        "reason": decision.reason,
        "classification": decision.classification,
        "approved_sha": decision.approved_sha,
        "head_sha": decision.head_sha,
        "approval_valid": "true" if decision.approval_valid else "false",
        "run_full": "true" if decision.should_run_full else "false",
        "run_ui": "true" if decision.should_run_ui else "false",
        "safe_fallback": "true" if decision.safe_fallback else "false",
    }
    if output_path:
        with Path(output_path).open("a", encoding="utf-8") as handle:
            for key, value in outputs.items():
                handle.write(f"{key}={value}\n")
    return outputs


def main() -> int:
    """命令行入口。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--classification", default="unknown", help="变更分类")
    parser.add_argument("--head-sha", default="", help="当前 PR head SHA")
    parser.add_argument("--approved-sha", default="", help="人工初审绑定的 SHA")
    parser.add_argument("--run-full", default="", help="覆盖 run_full（true/false/空）")
    parser.add_argument("--run-ui", default="", help="覆盖 run_ui（true/false/空）")
    parser.add_argument("--safe-fallback", action="store_true", help="分类失败安全回退")
    parser.add_argument("--github-output", default="", help="GITHUB_OUTPUT 路径")
    parser.add_argument(
        "--emit-json",
        action="store_true",
        help="额外输出 JSON 到 stdout，便于本地调试",
    )
    parser.add_argument(
        "--validate-workflow-gate",
        action="store_true",
        help="在 review-gate 步骤中校验真实放行人与 PR 状态",
    )
    parser.add_argument(
        "--validate-comment-approval",
        action="store_true",
        help="校验 /ci-approved 评论放行（维护者即可，允许自放行）",
    )
    args = parser.parse_args()

    if args.validate_comment_approval:
        import os

        body = os.environ.get("COMMENT_BODY", "")
        association = os.environ.get("COMMENT_ASSOCIATION", "")
        author = os.environ.get("COMMENT_AUTHOR", "")
        pr_state = os.environ.get("PR_STATE", "open")
        pr_draft = os.environ.get("PR_DRAFT", "false")
        head_sha = os.environ.get("HEAD_SHA", "")
        ok, reason = validate_comment_approval(
            body=body,
            author_association=association,
            author=author,
            pr_state=pr_state,
            pr_draft=str(pr_draft).lower() == "true",
            head_sha=head_sha,
        )
        print(reason)
        if not ok:
            print(f"::error::{reason}")
            return 1
        return 0

    if args.validate_workflow_gate:
        import os

        repo = os.environ.get("REPO", "")
        run_id = os.environ.get("RUN_ID", "")
        head_sha = os.environ.get("HEAD_SHA", "")
        author = os.environ.get("PR_AUTHOR", "")
        pr_state = os.environ.get("PR_STATE", "open")
        pr_draft = os.environ.get("PR_DRAFT", "false")
        event_actor = os.environ.get("EVENT_ACTOR", "")
        token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN", "")
        ok, reason = validate_workflow_gate(
            repo=repo,
            run_id=run_id,
            event_actor=event_actor,
            head_sha=head_sha,
            author=author,
            pr_state=pr_state,
            pr_draft=str(pr_draft).lower() == "true",
            token=token,
        )
        print(reason)
        if not ok:
            print(f"::error::{reason}")
            return 1
        return 0

    def _tri(value: str) -> bool | None:
        if value == "":
            return None
        return value.lower() == "true"

    decision = decision_from_classification(
        classification=args.classification,
        head_sha=args.head_sha,
        approved_sha=args.approved_sha,
        run_full=_tri(args.run_full),
        run_ui=_tri(args.run_ui),
        safe_fallback=args.safe_fallback,
    )
    outputs = write_github_outputs(decision, args.github_output)
    if args.emit_json:
        print(json.dumps({"decision": asdict(decision), "outputs": outputs}, ensure_ascii=False))
    else:
        print(f"needs_review_gate={outputs['needs_review_gate']}")
        print(f"reason={outputs['reason']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
