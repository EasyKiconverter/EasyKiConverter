# Code signing policy · 代码签名策略

[English](CODE_SIGNING_en.md) · [更新中心](UPDATE_CHECKING.md) · [隐私政策](../user/PRIVACY_POLICY.md)

## 当前状态

EasyKiConverter 是 GPL-3.0 开源项目。当前未启用生产签名，尚未获得 SignPath Foundation 授权。用户应核对具体发布记录。没有可信签名时，只能手动下载匹配的普通包并自行确认发布者。更新助手不执行这些文件。

## 发布路径

| 通道 | 启用时使用的服务 | 审批与限制 |
| --- | --- | --- |
| Stable | SignPath 与独立 Ed25519 密钥 | 正式标签。分别批准主程序和助手、最终安装器的签名请求 |
| Beta | SignPath 与独立 Ed25519 密钥 | RC 标签。仅提交项目自身程序 |
| Nightly | 普通发布 | 无人值守构建不使用基金会签名或自动安装 |

`config/windows-signing.json` 指定服务。只有 `config/update-trust.json` 同时登记通道公钥和可信 Windows 发布者才启用签名。仅修改服务名不会启用自动更新。撤销所有已登记密钥、无可用发布者、签名失败或审批超时会阻止签名发布。切勿为恢复发布而移除信任检查。

## 申请和人员分工

1. 对照 [SignPath 条款](https://signpath.org/terms)核查依赖许可、二进制来源、历史发行和隐私说明。确认所有团队成员都在 GitHub 和 SignPath 启用多因素认证。
2. 由维护者确认并公布提交者、审查者及签名审批人名单或对应团队链接。外部贡献必须经过团队审查，每笔签名请求都要人工批准。目前名单和服务授权待确认。
3. 通过[基金会申请页](https://signpath.org/apply)提交仓库、构建工作流、已有发行包和本策略。获批后按条款补充服务署名及真实角色。授权前不宣称已获签名。
4. 依据 [GitHub 集成指南](https://docs.signpath.io/trusted-build-systems/github)设置可信构建来源。两个制品配置均接受 GitHub Actions 的 ZIP。配置 `easyki-payload` 只签署 `easykiconverter.exe`、`easyki-update-worker.exe`、`easyki-log-worker.exe`；`easyki-installer` 只签署当次发布的安装器。校验产品名 EasyKiConverter 和一致的产品版本。第三方 DLL 不作为签名目标。

## 环境与密钥

在仓库的 Settings → Environments 为每个要启用的通道分别设置发布标签限制和审批人。保护可生成标签的分支和工作流。请勿把密钥发送到聊天或写入命令参数、源码、制品、日志。

| 环境 | 配置 |
| --- | --- |
| `windows-sign-stable`、`windows-sign-beta` | Secret `SIGNPATH_API_TOKEN` 仅授予提交权限。变量 `SIGNPATH_ORGANIZATION_ID`、`SIGNPATH_PROJECT_SLUG`、`SIGNPATH_POLICY_SLUG` 取自获批项目 |
| `update-stable`、`update-beta` | 每个环境使用不同的 `UPDATE_SIGNING_KEY`，内容为 32 字节 Ed25519 种子的标准 Base64 |
| `release-approval` | 配置必需审批人。缺失时正式发布保留草稿 |

仅经审查改用 `pfx` 时，才使用 `WINDOWS_SIGNING_PFX` 和 `WINDOWS_SIGNING_PASSWORD`。Nightly 维持普通模式时无需设置签名凭据。不要把测试信任锚写入生产配置。

### 在受控终端管理更新密钥

以下示例在仓库根目录运行。安装项目测试使用的 cryptography 依赖，提前准备项目外仅维护者可访问的加密存储目录。每个通道使用独立文件和强口令。

```powershell
$python = ".venv\Scripts\python.exe"
$key = "D:\PrivateKeys\easyki-stable.pem"
& $python tools/python/manage_update_keys.py generate stable $key
& $python tools/python/manage_update_keys.py public stable $key
```

工具独占创建加密 PKCS#8 文件，输出公钥和指纹。备份文件及口令应分开保管。在独立设备上试读备份。核实发布者叶证书 SHA-256 后，在受审改动中将 `publicKey` 登记到相应通道，将证书指纹登记到 `publishers`。两者均为 64 位小写十六进制。同步 Nightly 固定引用，避免触发标签发布，直到凭据就绪。

```powershell
& $python tools/python/manage_update_keys.py check stable $key
```

只有已获授权的维护者才可执行 `upload stable` 并传入同一文件路径。该操作要求输入环境全名，会通过 gh 标准输入覆盖 `EasyKiconverter/EasyKiConverter` 的对应环境 Secret。确认已登录正确账号且环境已受保护。命令不会替你创建环境或审批规则。

轮换时先分发同时信任新旧公钥和发布者的客户端，再切换签名端。撤销时将公钥的 `keyId` 或证书 SHA-256 加入 `revoked`，重新分发客户端。旧客户端无法凭网络下发的公钥自行建立信任，首次启用和紧急轮换可能需要手动安装可信版本。

## 验收

签名返回目录必须只包含约定文件，逐一验证产品信息、系统签名、时间戳及发布者指纹，再重建便携清单或打包安装器。最终制品摘要用于生成更新清单。上线前必须完成真实签名、下载、UAC 拒绝、升级、回滚和健康重启验收。离线模拟和工作流语法检查不能替代这些步骤。
