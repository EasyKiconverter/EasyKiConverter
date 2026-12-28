---
name: code-review
description: 对 EasyKiConverter 的工作区、提交或 Pull Request 进行只读、按风险排序且基于当前证据的审查。
---

# Code Review Skill

## 适用场景

当用户要求审查工作区、暂存区、提交或 Pull Request 时使用。本 Skill 严格只读，不实现修复、不提交、不推送、不修改远端设置。

## [版本管理](../../../VERSIONING.md)

只读核对 VERSION.txt、实际标签目标、分支归属、手动 ref 和 target_sha。检查 RC 与 Nightly 不能进入商店、旧维护版不能成为 Latest、草稿摘要和审批不可绕过。核对修复是否遗漏后续版本。

## 必读资料

- `AGENTS.md`
- `PROJECT_INSTRUCTIONS.md`
- `CLAUDE.md`
- `docs/developer/ai-development/PROJECT_CONTEXT.md`
- `docs/developer/ai-development/policy/AI_POLICY.md`
- 与改动领域相关的架构和测试文档

## 执行步骤

1. 先运行 `git status --short`、`git diff --stat`、`git diff --name-only`；暂存区审查另加 `git diff --cached --stat` 和 `git diff --cached --name-only`。
2. 记录当前 PR head SHA、审查基线、目标分支和改动范围，不把工作区已有改动归因于当前提交；审查期间 HEAD 更新后，重新检查受影响 diff。结论只适用于记录的 HEAD。
3. 仅读取关键 diff 和相关调用链；仓库存在 `.codegraph/` 时优先查询符号关系。
4. 按 P0/P1/P2/P3 风险排序，说明文件、位置、触发条件、用户影响和证据。
5. 检查测试是否真正覆盖失败模式，区分静态推断、自动化验证和商业工具验证。
6. 按 [AI 协作政策](../../policy/AI_POLICY.md) 的工程沟通要求区分审查意见，说明未验证范围和剩余风险。
7. 使用 Evidence Report 模板记录命令退出状态和商业 EDA 验证边界。

审查结论只适用于记录的 PR head SHA；旧评论或旧 CI 结果不能直接作为最新 HEAD 的验证结果。

## 禁止事项

- 不因为发现问题就直接编辑文件。
- 不把测试通过推断为跨平台、安装包或商业 EDA 实机通过。
- 不凭文件名、提交标题或用户描述猜测代码行为。
- 不输出无证据的确定性根因；证据不足时明确说明需要的日志或复现。
