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
    if author and actor == author:
        return False, "PR 作者不得为自己的提交放行"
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
    args = parser.parse_args()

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
