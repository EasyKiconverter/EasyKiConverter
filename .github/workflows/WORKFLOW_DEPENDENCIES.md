# GitHub Actions 工作流依赖关系

## 工作流分类

### 持续集成 (CI)
- `pr-ci.yml` - PR 分级检查编排：变更分类、人工初审门禁、并行调用 Build/Test、汇总 `PR Validation`
- `pr-review-approve.yml` - `/ci-approved` 评论放行，维护者可启动耗时矩阵（允许自放行）
- `build.yml` - 变更范围分类、分类器回归测试、QML 检查和多平台应用构建
- `test.yml` - 与应用构建并行的快速反馈及多平台 CTest 测试
- `docs-check.yml` - MkDocs 文档构建检查
- `actionlint.yml` - GitHub Actions 工作流检查
- `clang-format.yml` - 代码格式检查
- `comment-policy.yml` - 源码注释率与注释策略检查
- `security.yml` - 安全检查

### 夜间预发布
- `nightly-release.yml` 每天北京时间 02:17 或手动调用 [固定提交中的夜间矩阵](https://github.com/EasyKiconverter/EasyKiConverter/blob/24d9581bf4c1acd0287138ce2b880fc52a2f57f2/.github/workflows/nightly-packages.yml)。更新入口时保持工作流引用与 tooling_sha 一致。
- 源码分支由该提交的 nightly-version.yml 统一配置。构建、测试和打包只读，仅发布作业写入专用 nightly 标签与预发布。相同源码默认跳过。操作与异常恢复见[夜间构建指南](https://github.com/EasyKiconverter/EasyKiConverter/blob/24d9581bf4c1acd0287138ce2b880fc52a2f57f2/docs/developer/BUILD.md#nightly)。

### 持续部署 (CD)
- `pack-linux.yml` - Linux 打包
- `pack-macos.yml` - macOS 打包
- `pack-windows.yml` - Windows 打包
- `signpath-test.yml` - 手动验证 Windows 测试签名，不发布 Release
- `release-preflight.yml` - 同仓库版本分支或发布修复分支进入 master 前，只读验证安装包与校验和
- `release.yml` - 汇总各平台打包产物并发布 GitHub Release
- `deploy-docs.yml` - 文档部署

### 自动化与辅助
- `label.yml` - PR 自动标签
- `.github/actions/setup-env` - 环境配置 Composite Action
- `.github/actions/get-version` - 版本号提取 Composite Action (新增)
- `.github/actions/setup-msvc` - Windows MSVC 环境 Composite Action
- `.github/actions/setup-vcpkg` - vcpkg 环境 Composite Action

## 全局策略

### 并发控制 (Concurrency)
Build 和 Test 按工作流、事件类型和 Git 引用分组。同一组内的新运行取消旧运行，手动运行与 push 分组独立。夜间打包和正式发布不会自动取消正在执行的任务。

### 权限控制 (Permissions)
遵循最小权限原则，每个工作流显式声明所需的 `GITHUB_TOKEN` 权限（例如 `contents: read` 或 `contents: write`）。

来自 fork 的 PR 在需要平台构建或 UI 测试时，先等待 `external-pr-build-approval` 环境审批。分类器、资源检查和其他工作流按各自规则执行。仓库级 fork 工作流审批仍可能要求维护者先批准运行。

### 版本分支推送与发布 PR 去重

| 事件 | Build、Test 和 C++ 格式检查 | 依赖安全审查 |
| --- | --- | --- |
| 普通分支 push | 不触发 | 不触发 |
| 功能 PR → 版本分支 | 按 PR 变更范围执行 | 执行 |
| 版本分支 push，无匹配发布 PR | 按 push 变更范围执行 | 由 PR 执行 |
| 版本分支 push，已匹配发布 PR | 仅执行轻量分类，跳过重复任务 | 由 PR 执行 |
| 版本分支 PR → master | 按 PR 变更范围执行，平台任务验证合并结果 | 执行 |
| 手动运行 | 按所选工作流及参数执行，不参与去重 | 由 PR 执行 |
| Nightly | 独立打包流程构建和测试 | 不额外触发 |
| 正式版本标签 | 独立发布流程及产物验收 | 不额外触发 |

三个工作流的 push 入口只匹配 `vX.Y` 和 `vX.Y.Z`，例如 `v3.2` 和 `v3.1.16`。普通开发分支和
`ci_test` 分支可通过 PR 或手动运行验证。纯文档 push 仍使用路径忽略规则。

`change-scope` 使用只读权限查询本仓库中从当前版本分支指向 `master` 的开放 PR。只有来源仓库、
分支、HEAD SHA 全部一致且 GitHub 确认可合并，才输出 `duplicate_release_pr`，关闭重复的构建、测试、
格式、UI、资源及分类器测试任务。原始变更分类仍保留。API 超时、权限不足、响应异常、PR 有冲突或
合并状态未确定时，继续执行原有分类规则。PR 和手动运行不查询发布 PR，不会被这项优化跳过。
对于需要完整验证的发布 PR，同一提交的六项平台构建和六项平台测试只需由 PR 执行一次。

### 按变更范围选择检查

PR 工作流由 GitHub 事件触发；分支保护所需的检查工作流不使用 PR 级路径过滤，确保每个 PR 都能生成稳定状态。
随后由 `tools/python/classify_ci_changes.py` 根据目标分支到 PR HEAD 的完整 diff 选择工作流内的检查。分类器使用
`git diff --name-status -z --find-renames --find-copies`，因此删除和重命名文件的两个路径都会参与判断；无法取得
base/head SHA、无法读取完整 diff 或无法识别路径时，统一回退到完整验证。

```mermaid
flowchart TD
    Diff[完整变更文件列表] --> Classify[变更范围分类器]
    Classify --> Docs[文档检查]
    Classify --> Resources[静态资源检查]
    Classify --> Qml[QML 格式与 UI 定向测试]
    Classify --> Full[C++、构建配置、测试、工具或工作流完整构建测试]
```

分类规则和工作流对应关系如下：

| 变更范围 | 分类器结果 | 运行的主要检查 | 跳过的检查 |
|----------|------------|----------------|------------|
| 仅 Markdown、文档配置或文档模板 | `docs-only` | `docs-check` 与必需检查轻量入口 | 平台构建、CTest、clang-format、注释重任务 |
| 仅分类器及其回归测试 | `classifier-only` | Build 中的分类器测试、Python 回归测试 | 平台构建 |
| 仅 QML | `qml-only` | Build 中的 UI 检查 | 平台构建、C++ 格式检查 |
| 仅独立静态资源 | `resources-only` | Build 中的资源检查 | 平台构建、CTest |
| C++、普通测试、工具、依赖、CMake 或工作流 | `full` | 多平台构建、CTest、格式和相关策略检查 | 无 |
| 可安全识别的跨类型变更 | `mixed` | 运行所有适用的定向检查 | 不适用的定向检查和平台构建 |
| 无法安全分类或分类信息缺失 | `full-fallback` | 完整验证 | 无 |

- 仅 Markdown、文档模板或文档配置变更：保留文档构建，不运行平台 C++ 构建和 CTest；文档目录内的 JSON、YAML
  或其他非文档配置文件按完整验证处理，避免把可能影响工具或构建的文件误判为纯文档。
- 仅独立静态资源变更：运行资源完整性检查，不运行无关 C++ 构建。
- 仅 `src/ui/qml/` 下的 QML 变更：运行 QML 格式检查和 Linux UI 定向测试。
- C++、头文件、CMake、依赖、一般测试、Python 工具、打包配置或工作流目录中的 YAML 配置、
  `.github/actions/**` 配置变更：运行完整平台构建和测试；工作流 Markdown 和 Action 目录中的文档除外。
  仅当变更严格限定为
  `tools/python/classify_ci_changes.py` 和/或
  `tests/python/test_classify_ci_changes.py` 时，运行分类器定向测试，不触发平台构建；这两个文件与其他代码、测试或工具
  混合变更时仍回退到完整验证。
- 跨类型变更：同时运行所有适用检查；只要包含无法安全分类的路径，就执行完整验证。

文档-only PR 由 `pr-ci.yml` 分类为 `docs-only`，跳过 `review-gate` 与 Build/Test 调用；
`clang-format.yml`、`actionlint.yml`、`comment-policy.yml`、`security.yml` 和 `docs-check.yml`
仍直接在 `pull_request` 上运行轻量入口，保证必需检查稳定生成。分类器会在工作流内部跳过平台构建、格式和
注释重任务，注释策略在没有 C/C++ 变更时直接成功，依赖审查则正常完成无依赖差异的检查。
工作流 YAML 变更会由 `docs-check.yml` 校验依赖文档一致性，并由 `security.yml` 校验 Action 依赖风险。
`docs-check.yml` 本身也始终生成 `check-docs`，同时覆盖 AI 一致性、验证策略和测试样本校验；这些工作流的 PR
入口不使用路径过滤，因此不会因 required check 缺少运行而长期处于 pending。

### PR 人工初审与分级放行

```mermaid
flowchart TD
    PREvent[PR opened / synchronize / ready_for_review] --> Fast[快速检查 workflow 并行]
    PREvent --> Scope[pr-ci 变更分类]
    Scope -->|docs-only / resources-only 等轻量| Light[PR Validation 直接成功]
    Scope -->|full / mixed / qml-only 等| Gate[review-gate 等待环境审批]
    Gate -->|contributors 团队放行当前 head SHA| Build[Build 平台矩阵]
    Gate -->|放行后| Test[Test 平台矩阵]
    Build --> Agg[PR Validation 汇总]
    Test --> Agg
```

- 放行入口：GitHub Environments `external-pr-build-approval`（Required Reviewers = `contributors`）。
- 一次放行同时解锁 `pr-ci.yml` 中的 Build 与 Test，无需按平台或按工作流重复审批。
- SHA 绑定：审批作用在具体 workflow run 上；PR 有新 head 提交时 `concurrency: pr-ci-PR号`
  会取消仍在等待的旧 run，旧批准不能授权新提交。
- 同一提交重复审批或重新运行失败 Job 不会再开第二套矩阵；`PR Validation` 只在
  Build/Test 真正成功或确认无需耗时任务时通过，skipped/cancelled 不能绕过合并。
- Fork PR 同样先走 `pr-ci.yml` 门禁；`build.yml`/`test.yml` 在 `skip_review_gate=true`
  时不再重复 `external-pr-build-approval`，避免双重审批。
- **评论放行**：在 PR 评论 `/ci-approved` 即可启动耗时矩阵（`pr-review-approve.yml`）。
  评论者需为 OWNER / MEMBER / COLLABORATOR，**允许维护者放行自己的 PR**。
  命令绑定评论时的 head SHA，新提交需重新评论。与环境放行二选一即可，
  concurrency 按 `target_sha` 去重，避免同一 SHA 双套矩阵。
- 放行后校验：`pr_review_gate.py --validate-workflow-gate` 校验 PR 开放/非草稿与 head 绑定；
  评论路径由 `--validate-comment-approval` 校验命令、权限与 PR 状态。
  建议将 `external-pr-build-approval` 的 `prevent_self_review` 保持 false 或 true 均可
  （与“维护者即可自放行”策略一致）。
  **部署注意**：`issue_comment` 触发的工作流从**默认分支**解析。`pr-review-approve.yml`
  需合入默认分支后才会对新评论生效；在版本分支 PR 上可先用环境放行验证矩阵。
- 发布预检 `release-preflight.yml` 的三平台打包同样依赖 `review-gate`，与 PR CI 共用一次初审语义。

### 必需检查迁移（master）

master 当前 required status checks 含六个平台 `Build *` 名称。`pr-ci.yml` 通过 `workflow_call`
调用 Build/Test 后，检查名变为 `PR CI / Build / Build Linux (amd64)` 等嵌套形态，**不会**与旧
`Build Linux (amd64)` 字面匹配。

过渡方案（需维护者授权修改分支保护，禁止先删旧检查）：

1. 在 master required checks 中**新增** `PR Validation`（稳定汇总，覆盖轻量/放行/完整/失败语义）。
2. 保留旧六条 `Build *` 与 `Check clang-format` 等，观察一个版本周期。
3. 确认 `PR Validation` 在各类 PR（文档/资源/QML/全量/Fork）均按预期完成后，
   再申请移除已由汇总覆盖的六条 `Build *`，避免轻量 PR 永久 pending。
4. 版本分支直接 push 仍由 `build.yml`/`test.yml` 生成原名称检查，master 推送场景不受影响。

## 触发条件

| 工作流 | Push | PR | Tag | Schedule | Manual |
|--------|------|-----|-----|----------|--------|
| pr-ci.yml | ✗ | ✓ | ✗ | ✗ | ✓ |
| pr-review-approve.yml | ✗ | ✗ | ✗ | ✗ | ✗ |
| build.yml | ✓ | ✗ | ✗ | ✗ | ✓ |
| test.yml | ✓ | ✗ | ✗ | ✗ | ✓ |
| actionlint.yml | ✓ | ✓ | ✗ | ✗ | ✓ |
| clang-format.yml | ✓ | ✓ | ✗ | ✗ | ✓ |
| comment-policy.yml | ✗ | ✓ | ✗ | ✗ | ✗ |
| docs-check.yml | ✗ | ✓ | ✗ | ✗ | ✓ |
| security.yml | ✗ | ✓ | ✗ | ✗ | ✗ |
| nightly-packages.yml | ✗ | ✗ | ✗ | ✗ | ✗ |
| nightly-version.yml | ✗ | ✗ | ✗ | ✗ | ✗ |
| label.yml | ✗ | ✓ | ✗ | ✗ | ✗ |
| pack-linux.yml | ✗ | ✗ | ✗ | ✗ | ✓ |
| pack-macos.yml | ✗ | ✗ | ✗ | ✗ | ✓ |
| pack-windows.yml | ✗ | ✗ | ✗ | ✗ | ✓ |
| signpath-test.yml | ✗ | ✗ | ✗ | ✗ | ✓ |
| nightly-release.yml | ✗ | ✗ | ✗ | ✓ | ✓ |
| release-preflight.yml | ✗ | ✓ | ✗ | ✗ | ✗ |
| release.yml | ✓ | ✗ | ✓ | ✗ | ✓ |
| deploy-docs.yml | ✓ | ✗ | ✗ | ✗ | ✓ |

`label.yml` 使用 `pull_request_target` 事件处理来自 fork 的 PR，并只读取目标分支的标签配置。
表中的 `✓` 表示工作流具备该事件触发器。`build.yml` 与 `test.yml` 的 PR 路径统一由 `pr-ci.yml`
通过 `workflow_call` 调用，避免双入口重复平台矩阵；Nightly 与 Release 仍直接 `workflow_call`
或按标签/定时触发。PR 路径的快速检查（clang-format、comment-policy、actionlint、docs-check、
security）仍直接挂载 `pull_request`，无需人工初审。耗时 Build/Test 在 `pr-ci.yml` 的
`review-gate`（`external-pr-build-approval` 环境）放行后并行启动，一次放行覆盖两个矩阵。

### 正式版打包验收

同仓库 `vX.Y`、`vX.Y.Z` 或 `fix/release-recovery-vX.Y[.Z]` 向 master 提交发布 PR 时，
`release-preflight.yml` 从 PR 合并提交读取稳定版本号，调用三个平台的打包工作流。
版本分支 PR 始终运行完整构建和测试。安装包验证使用正式发布共用的
`verify-release-assets`，检查 16 个安装包、逐包 SHA256 与汇总清单。验收不创建标签、草稿或 Release。
PR 验收产物保留三天，不用于公开发布。正式发布从标签重新构建。

带注释标签的首行含 `[draft-only]` 时，标签推送流程止于草稿。缺少 `release-approval` 必需审核人或
无法读取保护规则时也保留草稿并跳过公开任务。手动执行仍需同一标签引用、目标 SHA 和环境审批。

### 手动构建或测试

在 Actions 页面分别选择 Build 或 Test。两者均支持按 Linux、Windows、macOS 或全部平台运行；
Test 还支持 `smoke` 快速反馈集合、按 `fast`、`integration`、`export-flow`、`slow` 标签
或精确的 CTest 名称选择。
精确名称优先于标签，无匹配时任务失败。测试任务只编译所选测试目标及其依赖，并不依赖 Build 工作流的产物。

```bash
gh workflow run build.yml --ref v3.1.16 -f platform=linux
gh workflow run test.yml --ref v3.1.16 -f platform=linux -f test_name=test_text_parsers
```

完整验证的 PR 另外运行 Linux amd64 快速反馈任务（文本、CADSTAR 和 P-CAD 解析测试）；
六个平台的完整测试仍并行执行。分支保护中若要求测试通过，需要将新的 Test 检查项加入规则。

## PR 检查分工

| 场景 | PR 中应执行的工作 |
|------|-------------------|
| 所有受保护分支的 PR | 保留必需检查入口和自动标签。用完整差异分类决定具体任务，确保纯文档 PR 的平台任务显示为跳过。 |
| 纯文档、QML 或资源 | 分别执行文档校验、QML 与 UI 定向测试或资源检查。依赖发生变化时仍由依赖审查判断。 |
| C++、测试、构建和打包配置 | 保留快速反馈、跨平台 CTest 和适用的格式、注释检查。调整 Build 与 Test 分工前，先确认 Test 是否覆盖应用目标的链接与启动，以及所有受保护分支的必需检查。 |
| 工作流或 Composite Action | 运行 Actionlint。分类器变更保留对应回归测试。集中评估当前 Workflow Lint、Build 与 Test 中重复执行的 Python 验证。 |
| 夜间重建、安装包、正式发布和文档部署 | 由各自的定时、手动、标签或推送触发器执行。 |

如果要减少 PR 页面上的状态项，应先盘点仓库规则集和旧版分支保护，再把必需检查迁移到稳定的汇总任务。
汇总任务应区分按规则跳过和实际失败。完成纯文档 PR、C++ PR 及来自 fork 的 PR 验证后，再调整旧检查。

## SignPath 测试签名

首次运行前，在 GitHub 的 `windows-sign-test` 环境配置审批人和允许的受信分支。将 CI 令牌保存为该环境的 `SIGNPATH_API_TOKEN`，避免仓库级同名密钥向其他作业开放。配置 `SIGNPATH_ORGANIZATION_ID` 和 `SIGNPATH_PROJECT_SLUG`，从 SignPath 独立核对测试证书 DER 的 SHA-256 指纹，将 64 位十六进制值存入环境变量 `SIGNPATH_TEST_CERT_SHA256`。不要使用发布证书或从待验证的制品提取预期指纹。

工作流进入默认分支后，从 Actions 手动选择已审查的分支。安装包要求 `VERSION.txt` 为正式版本号。工作流按当前提交调用 Windows 打包，使用 `test-signing` 依次签署三个程序和安装包。仅在临时托管运行器验签期间信任指定的自签名证书，沿用签名和时间戳校验。下载 `TEST-ONLY` 制品后仅在隔离环境测试，不用于正式安装或分发。

## 夜间构建与测试包

默认分支的 nightly-release.yml 通过 schedule 或 workflow_dispatch 调用锁定完整 SHA 的 `nightly-packages.yml`。仅在默认分支部署后生效。入口授权上限为 contents: write，实际只有 publish 获得写权限。切换维护线时修改 `nightly-version.yml` 并同步升级入口固定的提交。

```mermaid
flowchart LR
    A[master 调度] --> B[固定源码 SHA 和版本]
    B --> C[检查已发布版本]
    C --> D[六架构编译和 CTest]
    D --> E[打包并启动校验]
    E --> F[复算六包摘要]
    F --> G[串行上传和切换预发布]
```

同一提交默认跳过。重跑保留 30 天的源码记录，制品保留 7 天。失败恢复和手动触发见 [BUILD](../../docs/developer/BUILD.md#nightly)。

## 超时配置

| 工作流 | 超时时间 |
|--------|----------|
| build.yml (Linux) | 60 分钟 |
| build.yml (Windows) | 90 分钟 |
| build.yml (macOS) | 75 分钟 |
| release.yml | 180 分钟 |
| pack-windows.yml | 120 分钟 |

## 版本与发布边界

- [版本管理](../../docs/developer/VERSIONING.md)规定分支与标签。VERSION.txt 触发完整验证。Docs Check 在每个 PR 上检查派生文件和版本测试，纯文档仍跳过平台编译。
- release.yml 只接受标签 push 或明确的手动执行。手动执行的 refs/tags/ 引用、tag_name、target_sha 和检出提交必须一致。工作流按标签互斥，公开阶段跨版本串行。默认 pending 可能被替换，重试前先核对运行状态。
- 稳定标签 v3.2、v3.2.1 和历史三段式标签要求全部平台制品。v3.3-rc1 只要求两个架构各一份 AppImage 与 ZIP，发布为 Pre-release。每份文件都必须有 SHA256 校验和。
- release-approval 后再次校验提交与草稿文件摘要，按已公开稳定版本判断 Latest。Nightly 使用独立预发布流程。Flathub 和 AUR 需单独授权。
- Docs Check 运行 `test_version*.py`，覆盖共享版本向量、Git 历史、AppDir、换行与截图。Linux build-core 在上传前记录提交、架构、构建配置与程序摘要，四类打包任务下载后核对完整显示版本。发布日志与贡献者统一使用 release_policy.py 选出的可达区间，稳定发布排除 RC。
