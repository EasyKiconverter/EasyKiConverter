# 版本管理与发布

[English](VERSIONING_en.md)

从 3.2 起，X.Y 是功能正式版，X.Y.Z 是维护版。RC 冻结普通功能，Nightly 只供测试。应用默认仅提示稳定更新。

## 版本与生命周期

3.1.x 继续使用完整版本分支名，例如 `v3.1.16`。已有标签和 Release 不动。采用 Linux 内核的合并窗口和候选阶段，不承诺固定周期或 LTS。窗口内接受功能、架构重构和格式支持。维护者宣布冻结或进入 rc1 后只修复阻塞、回归、安全和必要兼容问题。正式发布后只接收缺陷、安全、稳定性和必要兼容修复。下一轮新功能进入下一系列。

```mermaid
flowchart LR
    A["3.1.16"] --> B["3.2-dev.20261212"]
    B --> C["3.2-rc1"]
    C --> D["3.2-rc10"]
    D --> E["3.2"]
    E --> F["3.2.1"]
    E --> G["3.3-dev.20270101"]
    F -.->|cherry-pick -x| G
```

数字顺序为 `3.1.16 < 3.2-dev.20261212 < 3.2-rc1 < 3.2-rc2 < 3.2-rc10 < 3.2 < 3.2.1 < 3.2.10 < 3.3 < 4.0`。

v3.2、3.2、3.2.0 比较等价，仅发布 v3.2。日期按 UTC，日内序号数值递增，+git 元数据不参与排序。主、次、补丁字段上限 65535，序号 1 至 2147483647，拒绝前导零和非法日期。旧版 beta.1 和 rc.1 只用于读取历史。忽略和提醒按等价版本匹配。更新检查沿用 GitHub Release、网络缓存和限流。安装条件与手动下载方式见[更新中心](../project/UPDATE_CHECKING.md)。

## 分支和修复同步

master 为正式主线。核对维护者计划、目标分支 VERSION.txt 和冻结通知。v3.2 负责 3.2 开发和维护，v3.3 负责下一窗口。一个问题一个分支，连续提交后 PR 回原版本分支。示例为 feat/format-v3.3、refactor/core-v3.3、fix/cache-v3.2、docs/help-v3.3。先修最早受影响的维护线，再用 git log --cherry 或补丁 ID 检查后续系列。逐线 cherry-pick -x，解决冲突、重测并关联原 PR。功能版合入 master 和远程操作需授权。分支和标签可能同名，始终显式使用 refs/heads/v3.2 与 refs/tags/v3.2。

## 操作与构建

CMake 配置时需要 Python 3.8 或更高版本，CI 使用 3.12。根目录 VERSION.txt 是唯一版本来源。QML 模块版本独立维护。

```bash
python tools/python/manage_version.py --check
python tools/python/manage_version.py --show 3.2-rc10 --json
python tools/python/manage_version.py --compare 3.2-rc2 3.2-rc10
python tools/python/manage_version.py --next feature
python tools/python/manage_version.py --next patch
python tools/python/manage_version.py --next rc
python tools/python/manage_version.py --nightly 20261212 --build 2 --sha abc1234
python tools/python/manage_version.py 3.2 --dry-run --json
```

移除 --dry-run 后在主题分支同步 VERSION.txt、vcpkg.json、MkDocs 和 Doxygen。稳定版同时更新 AppxManifest 与 AppStream，保留历史。先生成计划再替换，异常回滚。断电后核对 git diff 和 --check。CI 经 VERSION_FROM_CI 传入完整版本，CLI、日志和标题栏共享生成的版本头。

## 发布日志的比较范围

在完整 Git 历史上只考虑目标提交可达且版本更低的规范标签。功能版选择最高稳定版本，维护版优先同系列稳定版本。候选版优先同系列上一 RC，首个 RC 回退到稳定版。没有适用标签时包含全部可达历史。附注标签和轻量标签均使用完整引用，忽略标签创建时间。

例如 `v3.2-rc10` 可从 `v3.2-rc2` 开始统计，而 `v3.2` 跳过两个 RC，从 `v3.1.16` 开始统计。GitHub 变更和贡献者共用同一区间并排除合并提交。已有标签可用 `TAG_NAME=v3.2 python3 tools/python/release_policy.py range` 核对。准备阶段使用 `--generate-release-notes` 时以 HEAD 为终点，无需提前打标签。

## 版本文件和 Linux 制品核对

同步工具保留每个文件原有的 LF、CRLF、权限和历史记录。新增 AppStream 行沿用发布列表的换行。正式版与维护版只更新本项目截图元素中的标签，同时检查本地图片、最新发布记录和 MSIX 身份版本。开发版和 RC 保留上一稳定版的截图。生成分发材料时还要对照源码归档中的图片内容。

使用 `--package-version` 时必须通过 `-b` 指定独立目录，不能使用默认的 `build/`。普通配置会清除旧的打包版本覆盖，并重置与该覆盖一起写入的 `/usr` 安装前缀。

首次运行 `bash tools/linux/build-packages.sh all` 会使用独立构建目录。在已有 AppDir 上运行下列验证时，将示例版本换成实际目标。工具对照 `easykiconverter-build.json` 中的完整版本、提交、ELF 架构、构建配置和程序摘要，本地还核对工作树文件内容。程序必须在 10 秒内成功输出精确版本，包含任何 RC 序号和构建元数据。记录缺失或不匹配时停止。检查并移走旧 AppDir 后再构建，禁止给未知二进制补写记录。CI 在上传前记录来源，下载恢复执行权限后重新验证。记录用于防止误复用，不能替代签名。

```bash
python3 tools/python/manage_version.py --check --json
python3 tools/python/manage_version.py 3.2 --dry-run --json
python3 tools/python/verify_appdir.py verify build/EasyKiConverter.AppDir 3.1.16 "$(uname -m)"
python3 -m unittest discover -s tests/python -p 'test_version*.py'
```

## 平台映射

表中短横线表示禁止生成可升级安装包。Windows 资源的数字部分使用 CMake 三段加零，产品字符串保留完整版本。MSIX 保留第四段给商店。macOS 的两个 Bundle 字段都使用三段数字。DEB、RPM 和 Arch 保留原稳定版本文本，打包修订单独递增。

| VERSION.txt | Tag | Branch | CMake | MSIX | macOS | DEB / RPM / Arch |
| --- | --- | --- | --- | --- | --- | --- |
| 3.1.16 | v3.1.16 | v3.1.16 | 3.1.16 | 3.1.16.0 | 3.1.16 | 3.1.16 |
| 3.2-dev.20261212 | — | v3.2 | 3.2.0 | — | — | — |
| 3.2-rc1 | v3.2-rc1 | v3.2 | 3.2.0 | — | — | — |
| 3.2 | v3.2 | v3.2 | 3.2.0 | 3.2.0.0 | 3.2.0 | 3.2 |
| 3.2.1 | v3.2.1 | v3.2 | 3.2.1 | 3.2.1.0 | 3.2.1 | 3.2.1 |

各包管理器的后缀排序不同，MSIX 的 3.2.0.0 前也没有同系列可用数字位。RC 只提供 Linux AppImage 与 Windows 便携 ZIP。Nightly 还提供 macOS ARM64 和 Intel DMG，使用独立 Bundle 名称和标识；其中的应用包采用临时签名，未公证。Nightly 在 CLI 和 GUI 中使用独立的 Qt 应用名，默认配置、应用数据和组件缓存目录与正式版隔离。预发布不提供系统原生安装包或商店包，文件名包含完整版本和提交。

### 滚动 Nightly

master 入口锁定已审查工作流的完整提交。仅在 `nightly-version.yml` 指定源码分支（`refs/heads/v3.1.16`）。UTC 日期、运行号 × 100 加尝试次数（1–99）及短 SHA 组成 `3.1.16-dev.20261216.101+git.abcdef123456`，排序介于 3.1.15 和 3.1.16。保持 VERSION.txt 不变。全量重跑在 30 天内恢复源码 SHA，部分重试复用已成功的版本任务及保留 7 天的制品。

仅专用标签 `nightly` 可移动。一个预发布页面提供六个包。Nightly 不参与 Latest、正式历史基线、原生包或商店分发。总下载量徽章包含现存预发布资产的下载。参见[构建和恢复](BUILD.md#nightly)。

## 发布检查清单与恢复

1. 确认维护者授权、冻结状态和目标 SHA。检查 Issue #210、其他 P0/P1、变更日志、更新提示、版本一致性、全平台 CI、真实升级测试与 release-approval 的 Required reviewer。
2. RC 从对应系列分支发布，稳定版从对应版本分支或 master 发布。先检查远程标签、草稿、Release 和 pending 运行。经授权在最终提交创建带注释的标签。普通凭据推标签会启动工作流，禁止再 dispatch。GITHUB_TOKEN 推送不触发时，另获授权并确认默认分支已登记工作流，再以标签 ref、同名 tag_name、完整 target_sha 手动触发，核对 head_sha。
3. 审查草稿、说明、架构、逐文件校验和及 SHA256SUMS。审批后再核对提交和文件摘要。RC 为 Pre-release，永不 Latest。旧维护线不能替代更新的稳定版。
4. 失败保留日志和草稿。标签已存在时比较剥离后的提交，永不移动、覆盖或重建。已公开则停止。运行中或 pending 时等待，新 pending 可能替换旧任务。确认无活动运行后，经授权优先重跑失败任务，一次只用一条重试路径。摘要变化或目标不符时停止复核。

### 发布前验收与仅生成草稿

同仓库版本分支向 master 提交 PR 时，先核对合并提交的构建、测试和安装包验收。Linux、Windows 和 macOS 共生成 16 个安装包。验收任务只读，不创建标签或 Release，不能用 PR 产物代替标签构建。

仅需草稿时，在授权新建的带注释标签首行加入 `[draft-only]`。标签推送将校验并上传草稿，跳过公开任务。环境未配置必需审核人、保护规则查询失败时同样止于草稿。后续确需发布时，取得单独授权后确认环境审批已配置，使用同一标签 ref 和完整 SHA 手动运行。工作流会重新打包，需重新审核草稿和摘要。

## 稳定分发与验证边界

稳定版公开后，用已核验的完整 SHA 和 GitHub 标签源码归档生成新目录。确认实际 AUR 仓库的 git remote 和维护者身份，检查差异，运行 makepkg --printsrcinfo、makepkg --verifysource 和干净构建。新版本 pkgrel 从 1 开始，同版本修订用 --pkgrel 递增。禁止跳过 SHA256。推送需单独授权。

```bash
python tools/python/manage_version.py --distribution build/distribution --archive "$ARCHIVE" --sha "$SHA" --json
```

归档须含 Git 提交标记、VERSION.txt 和 AppStream。用 flathub-source.json 中的 URL、tag、commit 更新独立 Flathub manifest 的应用源，保留依赖固定值，运行 flatpak-builder 和 lint。确认身份并另获授权后提交 PR。主仓库 local.yml 仍使用本地源码。Linux 模拟不代表 Windows、macOS、商店或远程审批已通过。

[Linux](https://docs.kernel.org/process/2.Process.html) · [MSIX](https://learn.microsoft.com/en-us/windows/apps/publish/publish-your-app/app-package-requirements) · [Apple](https://developer.apple.com/documentation/bundleresources/information-property-list/cfbundleversion) · [Debian](https://www.debian.org/doc/debian-policy/ch-controlfields.html) · [RPM](https://rpm.org/docs/latest/man/rpm-version.7) · [Arch](https://man.archlinux.org/man/vercmp.8) · [GitHub](https://docs.github.com/en/actions/concepts/security/github_token)
