# EasyKiConverter AI Collaboration Policy

[中文版](AI_POLICY.md)

This tracked document is the single authoritative entry point for AI collaboration in the repository. It applies to Codex, Claude, Gemini, and other agents. Root-level `AGENTS.md`, `CLAUDE.md`, `PROJECT_INSTRUCTIONS.md`, and the Skill files are adapters or task procedures; they must not create a conflicting copy of this policy.

## Sources and precedence

1. Source code, tests, workflows, and configuration on the current branch are the factual baseline.
2. This policy defines collaboration boundaries; domain documents add format and module details.
3. Issues, pull-request comments, and historical plans are leads, not substitutes for current evidence.
4. Opening, saving, and round-tripping in a commercial EDA application count as software validation only when the exact environment and result are recorded.

Project rule files may be ignored by `.gitignore` for local convenience, but Git does not forbid tracking them; tracked rule files remain versioned. Untracked personal Agent configuration must not replace repository rules.

## Task boundaries

- Check the branch, baseline, and `git status --short` before work, and preserve existing changes.
- Read relevant source, tests, documentation, and workflows first; use CodeGraph before textual search when `.codegraph/` exists.
- Keep parsing and exporting deterministic. An LLM must not infer fields or perform coordinate, layer, or writer mapping.
- New formats follow `source Parser/Model → IR → target Exporter/Writer`; format-specific data must not bypass IR or disappear silently.
- Use mocks for network tests and repository fixture-path helpers with temporary directories for file tests. Do not access live services.
- Do not infer complete format support from a code entry point. Record automated tests, structural validation, and commercial EDA validation separately.
- By default, do not change unrelated runtime behavior, application identities, release artifacts, remote settings, or branch protection.

## Evidence ladder and Skill combinations

Use evidence in this order, and never let weaker evidence override stronger facts: current-branch source and tests → current fixtures/golden files → current logs and output files → focused tools or tests → trusted format references or version-pinned third-party research → commercial EDA round-trip in a fixed environment. If a fact remains unconfirmed, record `unknown` and request the required sample, log, or application result.

Keep Skill boundaries explicit: use `code-review` alone for read-only reviews; use `development` followed by `testing` for implementation; use `documentation` for bilingual documentation; use `format-research` for format research, then `parser-development` or `exporter-development` when implementation begins. Do not modify the reviewed object during a review phase.

## Standard evidence report

Use the [Evidence Report template](../EVIDENCE_REPORT_TEMPLATE_en.md) for code tasks. Record at least the baseline ref/commit, task boundary, read files, modified files, actual commands and exit status, unexecuted checks, environment blockers, commercial EDA validation status, and remaining risks. The CI classifier selects change scope; it does not replace module-level tests or format-semantic validation. Minimum verification steps come from [`verification-policy.json`](../verification-policy.json).

## Engineering communication

Write PRs, issues, commits, reviews and project emails for developers making a decision. Explain the reason, behavior change and impact. Match the detail to the problem. Omit empty sections, repetition and incidental implementation details. Replace promotional language, jargon and self-assessments with facts. Keep relevant trade-offs and limitations.

- Adapt the repository templates to the PR or issue. Distinguish completed work, pending work and implemented but unverified behavior. Report only actual test, review and compatibility evidence. Keep the required evidence report and quote relevant results without copying file lists, commits or review history into public descriptions.
- Keep Conventional Commits. Use an English type and optional English scope, a specific Chinese summary and, when helpful, a body explaining why.
- Locate each review finding and explain its trigger, cause and impact. Suggest a fix when useful. Separate blockers, non-blocking suggestions and unverified risks. Say when no issues were found. Personal preferences are not defects.

## Code, documentation, and verification

- Use `clang-format 21.1.8` for C++. Install it in the active virtual environment with `python -m pip install clang-format==21.1.8`. Upgrade the pin, CI and documentation together in a separate PR.
- Public C++ interfaces use Simplified Chinese Doxygen comments. Maintain Chinese/English documentation pairs.
- Every new or modified variable must have a Simplified Chinese comment, including member variables, function parameters, local temporaries, intermediate results, constants, and enumerators. Prefer trailing `///<` on declarations; use Doxygen `@param` or an adjacent comment for parameters, and an adjacent or trailing comment for local variables and intermediate results.
- Use Mermaid for non-trivial architecture, process, dependency, and state relationships.
- Evidence reports must distinguish executed, not executed, environment-blocked, and inferred results. Passing tests does not prove commercial EDA compatibility.
- The minimum verification policy is [`verification-policy.json`](../verification-policy.json). A Testing Skill may add checks for risk, but may not lower the minimum.
- Use [`EVIDENCE_REPORT_TEMPLATE_en.md`](../EVIDENCE_REPORT_TEMPLATE_en.md) for standard evidence reporting.

## Git operations

- Normal development modifies only the local worktree: no commit, push, or pull request by default.
- One reasonably complete issue or development theme maps to one topic branch; a topic branch may contain multiple related commits. Do not create a branch for every small edit, subtask, or individual commit.
- Create the topic branch from the version branch that owns the issue, and open the Pull Request back to that same version branch; do not commit directly to a version branch.
- No mandatory branch-name format was found in the repository; naming suggestions do not replace confirmation of the owning version branch.
- When the user explicitly requests a commit or pull request, confirm the target branch, scope, and active account first, then use the repository's Chinese Conventional Commit rules.
- Do not use destructive resets, force pushes, or removal of existing user changes.

## Adapter layers

| Entry | Purpose |
| --- | --- |
| `AGENTS.md` | Short entry for Agent environment and repository gotchas |
| `CLAUDE.md` / `PROJECT_INSTRUCTIONS.md` | Local tool compatibility entries; not independent policy sources |
| `docs/developer/ai-development/skills/*/SKILL.md` | Task-specific procedures |
| `SKILL.meta.json` | Machine-readable Skill boundaries and verification requirements |

This policy uses repository-relative links and does not depend on `master` or another mutable branch, so historical tags can reproduce the rules that existed at that revision.

## [Version policy](../../VERSIONING_en.md)

Confirm the phase using the maintainer-designated branch and VERSION.txt. The X.Y merge window accepts features. RC freeze and X.Y.Z maintenance admit only applicable fixes. Only an authorized Nightly workflow may move the dedicated nightly tag after verifying ownership, the old SHA and all six packages. Verify authority separately for first publication, retry, master merges, tags, workflows, publication approval, Flathub and AUR. Never move version tags or bypass approval.
