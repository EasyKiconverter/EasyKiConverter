# 更新中心与版本切换

[English](UPDATE_CHECKING.en.md) · [架构与状态机](../developer/ARCHITECTURE.md) · [版本规则](../developer/VERSIONING.md)

## 使用更新中心

点击标题栏版本号或更新通知即可进入更新中心，在应用内加载最近版本。可信更新可直接选择**下载更新包**，校验后选择**安装并重启**，确认后交给安装助手或系统服务。

当前分支尚未登记生产信任凭据。通道未配置密钥且没有撤销记录时，如果官方接口提供唯一匹配的软件包、地址、大小和 SHA-256，可以主动点击在应用内下载。此时仅校验文件完整性，请另行核对发布者。此类文件不会自动下载或安装。签名错误或签名元数据不完整时不允许回退为普通下载。分发类型、架构不匹配或接口不可用时可打开[官方发布页](https://github.com/EasyKiconverter/EasyKiConverter/releases)。缺少分发标记的开发版本无法自动选择软件包。

1. 打开更新中心，核对当前版本、安装类型和架构。选择通道，点击“检查更新”。手动检查跳过启动检查间隔。GitHub 限流时，正式版可尝试读取公开发布页面，冷却约一分钟。网页信息只能辅助人工选择。
2. 在“最近版本”中选择目标，查看说明、文件名和大小。列表最多展示五个匹配版本，受 GitHub 返回范围限制。更换通道本身不会替换软件。
3. 按目标选择“下载更新包”“下载重装包”或“下载旧版”。关闭对话框可在后台继续，也可暂停、继续或取消。中断后先刷新同一目标。恢复需要匹配的传输记录和服务器校验标识，条件变化可能从头下载。
4. 校验完成后可打开文件夹、稍后安装、安装并重启、预约任务完成后安装或退出时安装。请保存工作，关闭其他实例，核对确认框和系统授权提示。可在交接提交前取消预约或安装。安装重启针对应用。
5. 重启后核对实际版本和升级结果。降级前另行备份配置与工作文件，旧版可能无法读取新版数据或再次使用更新中心。重装、回退和跨通道切换须明确选择并确认，系统更新器仍可能拒绝降级。

### 设置与通道

| 选项 | 行为 |
| --- | --- |
| 正式版 Stable | 默认通道，使用正式发布标签 |
| 测试版 Beta | 当前发布流程使用 RC 标签，包类型少于正式版 |
| 夜间版 Nightly | 滚动 `nightly` 标签，要求发布正文中有一致且已完成的构建记录，通常只有当前构建可选 |
| 启动时自动检查 | 默认关闭，启用后默认间隔 24 小时。忽略版本只影响提醒 |
| 自动下载更新 | 默认关闭，仅考虑同通道、更新且符合信任要求的候选 |
| 退出时自动安装 | 默认关闭，需要已校验的合适目标、可用平台策略及安全退出条件。系统仍可能要求授权 |

偏好由 `ConfigService` 保存。检查缓存和本地的分通道序列记录用于减少请求、限制自动回退。缓存、网页和下载目录均不能授予安装信任。正式版和预览版分别记录已验证的最高语义版本及该版本的最高序列。较晚发布的旧分支维护版不会阻止主线新版自动更新。Nightly 独立按序列防回放。

```mermaid
flowchart TD
    A[Select release] --> B{Trusted manifest and matching package?}
    B -->|No| K{Manual download allowed and explicitly requested?}
    K -->|No| C[Release page or system updater]
    K -->|Yes| D
    B -->|Yes| D{Valid partial file and validator?}
    D -->|Yes| E[Request byte range]
    D -->|No| F[Start fresh]
    E -->|Changed representation| F
    E --> G[Stream to private staging]
    F --> G
    G -->|Pause| D
    G --> H{Length and SHA-256 match?}
    H -->|No| I[Discard invalid bytes]
    H -->|Yes| L{Trusted manifest?}
    L -->|Yes| J[Ready for install checks]
    L -->|No| M[Save only and verify publisher manually]
```

## 平台与安装助手

下表说明实现路径。生产签名尚未配置，真实平台升级尚待验收。清单收录某种包不保证可在应用内安装。

| 分发 | 条件与限制 |
| --- | --- |
| Windows 安装版 | 经发布者校验的独立助手等待主程序退出，在原目录调用 Inno Setup。可能需要 UAC。失败后可能需要手动修复 |
| Windows 便携版 | 校验 ZIP 内容和解包路径，在可写目录准备新副本，切换目录，健康检查失败时尝试恢复旧副本 |
| Windows MSIX | 使用系统管理的更新入口 |
| Linux AppImage | 识别运行中的镜像，检查可写位置和文件系统交换能力。健康检查失败时尝试换回 |
| Linux DEB / RPM | 核对系统包数据库，通过 `/usr/bin/pkcon` 与 PackageKit 授权安装，依赖系统策略 |
| Linux Arch 或未知类型 | 使用发行版工具或官方发布页 |
| macOS | 可选 Sparkle 2.11+，通过 `EASYKI_SPARKLE_FRAMEWORK` 提供审查过的框架。需要签名 appcast、Developer ID、签名应用及公证。框架独立检查目标、下载和安排重启，可能再次下载。Qt 不直接覆盖 DMG 内的应用。未配置时手动安装 |

### Windows 正常交接

`easyki-update-worker.exe` 与主程序分离。主程序检查任务并启动经过校验的助手副本，在助手就绪后备份配置。私有句柄承载握手。只有确认交接后主程序才正常退出。助手检查目录占用、文件摘要、版本与发布者，使用固定入口重启。握手超时请保留原程序，查看日志后再试。

```mermaid
sequenceDiagram
    participant UI as EasyKiConverter
    participant W as easyki-update-worker
    participant OS as Windows
    participant N as Target app
    UI->>UI: Check tasks
    UI->>W: Start verified copy with private handles
    W->>W: Validate request and package
    W-->>UI: Ready
    UI->>UI: Recheck tasks and back up settings
    UI->>W: Commit
    W-->>UI: Acknowledge
    UI->>UI: Close normally
    W->>OS: Wait for parent exit and check conflicts
    W->>OS: Install or swap portable directory
    W->>N: Start fixed executable
    N-->>W: Report target health
    W->>W: Record outcome
```

## 故障恢复与日志

```mermaid
flowchart TD
    A[Failure or interruption] --> B{Files changed?}
    B -->|No| C[Keep original and retry after diagnosis]
    B -->|Possibly| D{Reversible swap available?}
    D -->|Yes| E[Attempt rollback]
    E -->|Confirmed| F[Verify original version and settings]
    E -->|Failed| G[Inspect log and repair manually]
    D -->|No or unknown| G
    G --> H[Check installed version before retry]
```

1. 限流或断网时稍后重试。摘要不符时重新下载。签名、发布者或目标不符时停止安装并核对来源。任务忙时等待导出或验证结束。授权被拒时检查系统策略。
2. 在更新中心点击“查看升级日志”。Windows 使用 `%LOCALAPPDATA%\EasyKiConverter\Updates\<安装标识>\update.log`，Linux 使用 `QStandardPaths::GenericDataLocation/easykiconverter-update-<标识>/update.log`。macOS 可查系统控制台的应用和 Sparkle 日志。反馈时附原版本、目标、架构、阶段和错误码，去除个人路径、临时下载链接与凭据。
3. 若显示恢复未完成，请保留事务记录，检查原程序是否能启动，必要时从官方渠道重装已知可用版本。安装准备阶段在 `QStandardPaths::AppConfigLocation/update-backups/<事务标识>/` 保存 `config.json` 和 `components.json`。先备份当前数据，确认兼容后再人工恢复所需内容。系统安装包不保证自动回滚，配置快照不覆盖所有用户文件。助手与恢复点共用事务 UUID，最后写入的 `transaction.json` 记录源版本、目标版本和两个文件的摘要。清理时保留本次已结束的恢复点及另外两份最近已结束的恢复点。待处理、需要人工恢复、无标记、内容修改过或含额外文件的目录留待人工检查。通知按最近 32 个事务标识与结果组合去重。Linux 写入启动回执后仍要等待助手提交最终状态。
4. Windows 便携版主目录完全缺失时，常规升级入口不可用。助手需要运行中的主程序通过私有句柄交接，直接双击助手无法恢复。请保留同级的 `<目录名>.easyki-<事务标识>.old` 和 `.new` 目录，以及记录目录中的 `portable.swap`、`transaction.txt` 和日志。不要混合覆盖目录或执行未经核验的备份程序。将已验证的官方便携包解压到另一个空目录，确认兼容后仅恢复个人数据。

## 清单与签名

`tools/python/update_manifest.py` 定义 `update-<完整版本>.json` 及分离签名 `.json.sig`。签名覆盖按键排序、无额外空白的规范 JSON 原始字节，最大 64 KiB。签名是 64 字节 Ed25519 签名的标准 Base64 编码，无换行。

| 字段 | 校验规则 |
| --- | --- |
| `schemaVersion` / `applicationId` | 整数 1 和 `EasyKiConverter` |
| `channel` / `version` / `tag` / `commit` | `stable`、`beta` 或 `nightly`，无前缀版本，匹配版本的 v 或 V 标签或 `nightly`，40 位小写十六进制提交 |
| `issuedAt` / `expiresAt` | Unix 秒。正式、测试和夜间分别有效 90、30、7 天 |
| `sequence` / `keyId` | 正整数序列，通常为运行 ID 乘 100 加尝试次数。公钥原始字节的 SHA-256 小写十六进制指纹 |
| `assets` | 按 `name` 排序，每项另含 `platform`、`architecture`、`distribution`、`size`（1 字节至 1 GiB）、`sha256`。拒绝未知字段、重复项和缺项 |

`inventory()` 对 x86_64 和 arm64 枚举完整矩阵。所有通道包括 Windows 便携包和 Linux AppImage，正式和夜间另含 macOS DMG，正式另含 Windows 安装版、MSIX 和 Linux DEB、RPM、Arch，共 16、4、6 个文件（正式、测试、夜间）。清单不能指定任意 URL 或命令。

## GitHub Actions 发布

```mermaid
flowchart TD
    A[Release or Nightly caller] --> B[Resolve tag and commit]
    B --> C[Build Windows packages and sign if enabled]
    B --> D[Package Linux and macOS]
    C --> E[Check artifact matrix]
    D --> E
    E --> F[Generate canonical manifest]
    F -->|Manual| K[Verify inventory and publish packages only]
    F -->|Signed| G[Sign in protected channel environment]
    G --> H[Verify signature and staged assets]
    H --> I[Publish packages and manifest pair]
    G -->|Missing credentials| J[Block publication]
```

1. 维护者在受审的 `config/update-trust.json` 按通道分别登记不同的 32 字节 Ed25519 公钥（64 位小写十六进制），在 `publishers` 登记 Windows 签名证书 SHA-256 指纹。构建时嵌入信任。轮换时先让客户端同时信任新旧公钥，再切换签名。将撤销的公钥指纹加入 `revoked` 并重新分发客户端，旧客户端可能需手动修复。
2. 按[代码签名策略](CODE_SIGNING.md)配置受保护环境和独立的 Ed25519 密钥。正式版与测试版启用签名后使用 SignPath，夜间版默认普通发布。只有显式选择 PFX 服务时才配置证书文件和密码。
3. 构建前按受审信任文件分别判断 Stable、Beta、Nightly。未登记公钥的通道执行普通发布（`manual`），仍校验制品矩阵和摘要、保留审批，不请求签名凭据，也不附加更新清单和签名。已登记公钥的通道执行签名发布（`signed`），必须有可用公钥和 Windows 发布者。凭据缺失、密钥全部撤销、配置异常或验证失败时阻止签名发布。签名失败不得自动转普通发布。
4. 修改发布工具后，先提交受审工具，再单独将 `nightly-release.yml` 的可复用工作流和 `tooling_sha` 同步到该完整提交。确保仓库历史保留该提交，合并时避免压缩丢失引用。运行 `python tools/python/check_nightly_pin.py`。Workflow Lint 会检出完整历史并校验两个引用及工具文件内容。
5. macOS 另需为 `SUFeedURL` 配置官方 `releases/latest/download/appcast.xml` 和 `SUPublicEDKey`，启用签名订阅源、包标识校验与解压前验证，关闭框架自主检查和自动安装。发布方还需生成签名订阅源并验证目标 URL、长度与清单相符。通用清单不能代替此步骤。

## 验收

在仓库根目录按[测试指南](../developer/TESTING_GUIDE.md)准备环境。Windows 下将解释器替换为 `.venv\Scripts\python.exe` 并在 PowerShell 设置 `$env:QT_QPA_PLATFORM='offscreen'` 后单独执行 ctest。

```sh
.venv/bin/python -m unittest discover -s tests/python -p 'test_*.py'
.venv/bin/python tools/python/build_project.py --test
QT_QPA_PLATFORM=offscreen ctest --test-dir build -R 'update|manifest|install|qml' --output-on-failure --no-tests=error
```

自动化检查应覆盖模拟网络、签名篡改和过期、通道隔离、断点续传、忙碌与取消、重启结果及恢复。核对 CTest 实际列出的测试与跳过项。使用隔离的测试密钥和临时目录。

人工验收应在每个目标架构的可还原环境中使用受信任安装包，分别检查升级、重装、降级、切换通道、授权拒绝、文件占用、中断和健康检查失败。逐项记录原版、目标、安装位置、签名状态、实际重启版本、配置保留和日志。模拟助手、静态审查和编译通过不能证明真实安装成功。
