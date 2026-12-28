# 贡献指南

[English version](CONTRIBUTING_en.md)

感谢您对 EasyKiConverter 项目的关注！我们欢迎各种形式的贡献，包括但不限于代码提交、Bug 报告、功能建议和文档改进。

## 邮件群组与任务协作

[EasyKiConverter 邮件群组](https://groups.google.com/g/easykiconverter)用于讨论开发方案、使用反馈、测试和任务认领。群组地址为 `easykiconverter@googlegroups.com`。欢迎所有人参与，也欢迎使用 AI 辅助贡献；贡献者需要对更改负责，提交 PR 前完成适用测试并说明结果。详见 [AI 辅助贡献说明](https://github.com/EasyKiconverter/EasyKiConverter/issues/238)。

GitHub Issue 用于记录问题、任务状态和验收结果，Pull Request 用于提交和审查代码。认领任务前请检查现有 Issue；可在相关邮件或 Issue 中说明计划负责的范围，并将邮件、Issue 和 PR 相互关联。完成任务或无法继续时，请更新对应 Issue；多人参与时分别说明各自负责的部分。

邮件请使用纯文本和清晰的主题，在同一会话中保留必要的引用并逐段回复。截图和导出文件可放在对应的 Issue 或 PR 中，再在邮件里提供链接；涉及隐私或第三方数据时，请先确认适合公开。项目的代码提交流程仍以 GitHub PR 为准；如使用邮件发送补丁，请先与维护者确认审查方式。

测试反馈应说明软件及目标 EDA 版本、操作系统、元器件编号、导出设置、复现步骤、预期与实际结果；界面或导出显示问题请尽可能附截图。开始开发前，请与维护者确认工作所属的版本分支，并从该分支创建主题分支。

## 如何贡献

### 报告 Bug

先搜索已有 Issue，确认当前版本是否仍有问题。提供最小输入、复现步骤、预期和实际结果、软件与系统版本。自行构建时补充 Qt、CMake 和编译器版本。附日志或样本前请移除敏感信息。

### 提出功能建议

说明实际任务、当前障碍和希望得到的结果。具体例子有助于讨论，实现建议和替代方案可选。

### 提交代码

#### 开发环境设置

1. Fork 本项目到您的 GitHub 账户
2. Clone 您的 Fork 到本地：

```bash
git clone https://github.com/your-username/EasyKiConverter.git
cd EasyKiConverter
```

3. 添加上游仓库：

```bash
git remote add upstream https://github.com/EasyKiconverter/EasyKiConverter.git
```

4. 从问题所属的版本分支创建工作分支：

```bash
git fetch upstream <version-branch>
git switch -c <topic-branch> --track upstream/<version-branch>
```

一个相对完整的问题或开发主题对应一个工作分支。一个工作分支可以包含该问题所需的多个相关修改和多个提交；不要为每个小改动、子任务或单个提交创建新分支。当前仓库没有发现强制的分支命名校验，`fix/cache-safety-v3.2`、`feat/allegro-export-v3.3` 等仅作为便于识别的命名建议。

在 Fork 流程中，`upstream` 用于获取正式仓库的版本分支，`origin` 仅用于推送您的工作分支。

#### 代码规范

**C++ 编码规范：**

- 类名使用大驼峰命名法（PascalCase）：`ComponentService`
- 变量名使用小驼峰命名法（camelCase）：`m_componentList`
- 常量使用全大写下划线分隔（UPPER_SNAKE_CASE）：`MAX_RETRIES`
- 成员变量使用 `m_` 前缀：`m_isDarkMode`
- 命名空间使用小写：`EasyKiConverter`

**QML 编码规范：**

- 组件命名使用大驼峰命名法（PascalCase）：`ModernButton`
- 属性命名使用小驼峰命名法（camelCase）：`componentId`
- ID 命名使用小驼峰命名法（camelCase）：`componentInput`
- 使用 4 空格缩进

**注释规范：**

- 类和公共方法添加 Doxygen 风格注释
- 复杂逻辑添加行内注释
- 使用 `///` 或 `/** */` 格式的注释
- **文件编码**: 所有文件必须使用 **UTF-8 (无 BOM)** 编码。严禁使用带有 BOM 的 UTF-8 或本地编码（如 GBK）。
- **工具校验**: 在提交代码前，请务必使用项目提供的编码转换工具对代码进行格式化处理。
  - 工具路径：`tools/python/convert_to_utf8.py`
  - 使用命令：`python tools/python/convert_to_utf8.py`
  - 该工具将自动确保所有 `.cpp`, `.h`, `.qml`, `.cmake` 等文件均符合 UTF-8 无 BOM 规范。

#### 架构要求

- 遵循 MVVM 架构模式
- View 层（QML）只负责界面展示
- ViewModel 层负责 UI 状态管理
- Service 层负责业务逻辑
- Model 层负责数据存储

**导出服务架构**：

- 使用两阶段流水线并行架构（Fetch → Export）
- Fetch 阶段：网络 I/O 并发任务，默认并发度由网络层统一控制（当前为 10）
- Export 阶段：并行完成 IR 构建、格式转换和文件写入
- 阶段间通过线程安全的有界队列通信
- 详见：[ADR-002: 流水线并行架构](../project/adr/002-pipeline-parallelism-for-export.md)

#### 分支和 PR 流程

项目按问题或主题组织开发，不采用固定的 `feature/* → dev → master` 流程。工作分支应从该问题所属的版本分支创建，完成后 PR 必须回到创建它时对应的同一版本分支；不要直接向版本分支提交。

```mermaid
flowchart LR
    V[所属版本分支] --> W[问题或主题工作分支]
    W --> C[多个相关提交]
    C --> P[Pull Request 回到同一版本分支]
    P --> R[审查与 CI]
    R --> M[维护者合并]
```

版本分支由维护者根据发布计划确定，例如 `v3.2`。贡献者不应自行推断所有工作都应合并到 `master` 或 `dev`；创建分支前应确认目标版本分支。

#### 提交流程

1. 提交您的更改：

```bash
git add .
git commit -m "fix(export): 修复封装解析"
```

2. 推送工作分支：

```bash
git push origin <topic-branch>
```

3. 在 GitHub 上创建 Pull Request：目标分支选择创建工作分支时对应的 `<version-branch>`，不要默认选择 `master`。

#### 提交信息规范

使用语义化提交信息：

- `feat:` 新功能
- `fix:` Bug 修复
- `docs:` 文档更新
- `style:` 代码格式调整（不影响功能）
- `refactor:` 重构（既不是新功能也不是 Bug 修复）
- `perf:` 性能优化
- `test:` 测试相关
- `chore:` 构建过程或辅助工具的变动

类型和可选范围用英文，摘要用中文写明具体改动。例如 `fix(ui): 补齐符号库导入组件资源`。需要解释取舍时再补充正文。

#### Pull Request 要求

提交前检查代码风格、兼容性和相关文档。说明遇到的问题、行为变化和实际验证结果，关联相关 Issue。小修复可用一段话，复杂改动可分节解释取舍、兼容性影响和迁移方式。需要时附截图或使用示例。写明失败或未执行的验证，删去空章节。

### 改进文档

文档是项目的重要组成部分。如果您发现文档有错误、不清晰或需要补充，欢迎提交改进：

- 修正拼写和语法错误
- 添加缺失的说明
- 改进示例代码
- 添加图表或截图
- 翻译文档到其他语言

## 代码审查

所有代码改动都需要审查。检查功能、架构、风格、测试、文档和兼容性。指出具体位置，说明触发条件、原因和影响，必要时给出修复建议。标明哪些问题阻塞合并，哪些是建议或待验证风险。作者应回应反馈，有不同判断时说明依据。

## 发布流程

从 3.2 起，X.Y 是功能正式版，X.Y.Z 是维护版。RC 冻结普通功能，Nightly 只供测试。应用默认仅提示稳定更新。 [版本管理与发布](VERSIONING.md)

正式发布前，发布工作流会先完成跨平台打包、制品校验、SHA256 清单生成并创建 Draft Release。
维护者应完成以下检查：

- [ ] 确认版本号、更新日志和发布说明已完成
- [ ] 检查全部平台制品、文件名和 SHA256 校验和
- [ ] 确认 GitHub `release-approval` Environment 已配置至少一名 Required reviewer
- [ ] 人工验收 Draft Release 后批准 `Publish approved release` job

公开发布位于独立的 `Publish approved release` job，并受 `release-approval` Environment 保护。
没有 Required reviewer 的仓库 Environment 不提供有效的人工发布门禁；不得直接推送受保护的版本分支，
也不得将未验收的制品公开为稳定 Release。

## 行为准则

- 尊重所有贡献者
- 建设性地提出意见
- 接受不同的观点
- 保持专业和礼貌
- 避免使用攻击性语言

## 获取帮助

如果您在贡献过程中遇到问题，可以通过以下方式获取帮助：

- 在 Issue 中提问
- 在 Pull Request 中请求帮助
- 联系项目维护者

## 许可证

通过提交代码，您同意您的贡献将根据项目的 GPL-3.0 许可证进行许可。

## 致谢

感谢所有为 EasyKiConverter 项目做出贡献的开发者！您的贡献使这个项目变得更好。
