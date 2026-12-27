# CLI 模式使用说明

EasyKiConverter 支持命令行模式，可以在不打开 UI 界面的情况下进行转换操作。

## 子命令

```bash
# 转换 BOM 表
easykiconverter convert bom -i <bom_file> -o <output_dir> [options]

# 转换单个元器件
easykiconverter convert component -c <lcsc_id> -o <output_dir> [options]

# 批量转换
easykiconverter convert batch -i <component_list_file> -o <output_dir> [options]

# 转换符号库文件（可指定多个输入库；当前支持 KiCad .kicad_sym 输入）
easykiconverter convert library -i <library_file> -o <output_dir> --target-format <id> [options]
```

`convert library` 将已注册导入器解析出的符号 IR 直通导出为目标符号库。当前唯一具备解析回调的注册导入器是 `kicad-symbol-lib`；这不是“任意输入格式”能力。详见 [KiCad 符号库输入](developer/KICAD_SYMBOL_IMPORT.md)。

`convert library` 的 JSON 结果遵循与其它子命令一致的部分失败契约：输入与导出全部成功时 `status` 为 `success` 且 `success` 为 `true`（退出码 0）；存在失败输入文件或失败导出条目、但至少一个符号成功导出时 `status` 为 `partial_failure` 且 `success` 为 `false`（JSON 模式退出码 3）；没有任何符号导出成功时 `status` 为 `failed` 且 `success` 为 `false`（JSON 模式退出码 4）。目标库内同名符号会按导入批次唯一化（追加 `#n` 后缀并循环验证唯一），重命名记录在结果的 `renames` 数组（含 `task_id`、`original_name`、`target_name`）与 `diagnostics` 中；条目编号使用确定性的内部任务 ID（`IMPORT_000001` 形式），与符号名解耦。

## 通用参数

| 参数 | 简写 | 描述 | 默认值 |
|------|------|------|--------|
| `--input` | `-i` | 输入文件路径 | - |
| `--output` | `-o` | 输出目录路径 | - |
| `--lib-name` | | 导出库名称 | EasyKiConverter |
| `--component` | `-c` | LCSC 元器件编号 | - |
| `--target-format` | | 目标格式（kicad/altium/xpedition/allegro/pads/eagle/pcad/cadstar/orcad/librepcb/horizon） | kicad |
| `--symbol` | | 导出符号库 | true |
| `--footprint` | | 导出封装库 | true |
| `--no-symbol` | | 不导出符号库 | false |
| `--no-footprint` | | 不导出封装库 | false |
| `--json-report` | | 将逐元器件产物状态写入导出目录以外的 JSON 文件；遵守 `--no-overwrite` | - |
| `--timeout` | | 整次导出的时限（秒）；0 表示不设置总时限 | 0 |
| `--3d-model` | | 导出 3D 模型（默认 WRL 格式） | false |
| `--3d-model-format` | | 3D 模型格式（wrl/step/both） | wrl |
| `--datasheet` | | 导出数据手册 | false |
| `--preview` | | 导出预览图 | false |
| `--3d-path-mode` | | 3D 模型路径模式（relative/absolute） | relative |
| `--symbol-description` | | 符号库描述文本 | - |
| `--footprint-description` | | 封装库描述文本 | - |
| `--weak-network` | | 弱网模式（超时翻倍、增加重试、降低并发） | false |
| `--update-mode` | | 更新模式（仅导出缺失或已更改的文件） | false |
| `--no-overwrite` | | 不覆盖已存在的文件 | false |
| `--cache-dir` | | 设置磁盘缓存目录 | 配置文件中的缓存目录 |
| `--cache-size-mb` | | 设置磁盘缓存大小上限（MB） | 配置文件中的缓存上限 |
| `--progress` | | 显示进度条 | false |
| `--quiet` | `-q` | 安静模式 | false |
| `--debug` | `-d` | 调试模式 (生成详细报告) | false |
| `--completion` | | 生成 Shell 补全脚本 | - |

JSON 报告按元器件和产物记录状态、错误、缓存与复用标志；导出阶段没有提供最终路径时，`path` 为 `null`。没有模型 UUID 时，`reason` 为 `no_model_uuid`。报告文件使用原子写入。

## 默认导出选项

CLI 模式默认导出以下内容：
- 符号库 (Symbol)
- 封装库 (Footprint)

**注意**：
- 默认不导出 3D 模型、预览图和数据手册
- 需要 3D 模型时传入 `--3d-model`；KiCad 默认使用 WRL，Altium 会自动收敛为 STEP 并嵌入 PcbLib
- Altium 默认覆盖库文件。使用 `--no-overwrite` 向已有 SchLib 和 PcbLib 追加新组件，同名组件保留原内容。暂不支持 `--update-mode`。
- Xpedition 导出符号和封装 ZIP 包，并可通过独立阶段输出 WRL/STEP 三维模型；当前不会写入 Xpedition 原生 3D 关联
- PADS 当前导出 ASCII Schematic Decal 符号、Part Type 器件关联和 PCB Decal 封装；传入 `--3d-model` 时由独立阶段输出 WRL/STEP 文件，更新、追加和重试模式会被拒绝
- Eagle 当前可导出包含 Symbol、Package、DeviceSet 和引脚到焊盘关联的 XML `.lbr` 库；`--3d-model` 由独立阶段输出 WRL/STEP 文件，但不会伪造受管 `package3d` 关联，更新、追加和重试模式会被拒绝
- P-CAD 导出包含独立的 ASCII 原理图库（`_PCAD_SCH.lia`）、PCB Library（`.lia`）和独立 WRL/STEP 三维模型阶段；复杂符号图元、更新、追加和重试模式会被拒绝并生成诊断
- CADSTAR 当前导出 UTF-8 ASCII `.lib`，完整模式包含 Component、Package、Pad 和 Part 关联；3D 模型由独立阶段输出，不写入未经验证的 CADSTAR 私有模型关联，更新、追加和重试模式会被拒绝
- 需要数据手册时传入 `--datasheet`
- 普通模式不生成详细报告，仅在调试模式 (`--debug`) 下生成

## 缓存配置

CLI 模式会复用与 GUI 相同的元器件磁盘缓存。可以通过命令行覆盖本次运行使用的缓存目录和缓存大小上限：

```bash
easykiconverter convert component -c C12345 -o ./output \
  --cache-dir /tmp/easykiconverter-cache \
  --cache-size-mb 2048
```

说明：
- `--cache-dir` 指定本次运行使用的缓存根目录；必须是空目录或包含 EasyKiConverter 所有权标记，根目录、用户主目录和符号链接目录会被拒绝。
- `--cache-size-mb` 的有效范围为 `1` 到 `1048576`。
- 在 GUI 中修改缓存目录时，应用只在编辑完成后校验并迁移可验证归属的条目；目标目录冲突或迁移失败时保留源目录并维持原配置。
- 3D 模型缓存保存在缓存目录的 `model3d` 子目录，默认不参与 LRU 容量淘汰，避免频繁重新下载大文件。
- 清空缓存只将已验证归属的条目移入系统回收站；未知内容和回收站失败的条目保留，不执行永久删除。

## 自动补全

EasyKiConverter 支持 Shell 自动补全，包括参数选项和动态补全 LCSC ID。

### Bash 补全

```bash
# 临时启用 (当前会话)
eval "$(easykiconverter --completion bash)"

# 永久启用
easykiconverter --completion bash >> ~/.bash_completion
echo 'source ~/.bash_completion' >> ~/.bashrc
```

### Zsh 补全

```bash
# 临时启用 (当前会话)
eval "$(easykiconverter --completion zsh)"

# 永久启用
mkdir -p ~/.zsh
easykiconverter --completion zsh > ~/.zsh/_easykiconverter
echo 'fpath=(~/.zsh $fpath)' >> ~/.zshrc
echo 'autoload -Uz compinit && compinit' >> ~/.zshrc
```

### Fish 补全

```bash
# 永久启用
easykiconverter --completion fish > ~/.config/fish/completions/easykiconverter.fish
```

### 补全功能

- 参数选项补全：自动补全 `--help`, `--input`, `--output` 等选项
- 子命令补全：自动补全 `convert`, `bom`, `component`, `batch` 等子命令
- 文件补全：输入 `-i` 后自动补全 `.xlsx`, `.csv` 等文件
- 目录补全：输入 `-o` 后自动补全目录路径
- **LCSC ID 动态补全**：输入 `-c` 后自动补全已缓存的元器件编号

## 使用示例

```bash
# 默认导出 (符号库 + 封装库)
easykiconverter convert bom -i my_project.xlsx -o ./kicad_libs

# 导出 KiCad 符号库、封装库和 3D 模型（默认 WRL 格式）
easykiconverter convert bom -i my_project.xlsx -o ./output --3d-model

# 导出 Altium SchLib/PcbLib（3D 模型固定嵌入 STEP）
easykiconverter convert bom -i my_project.xlsx -o ./output --target-format altium --3d-model

# 导出所有内容，包括预览图
easykiconverter convert bom -i my_project.xlsx -o ./output --3d-model --preview

# 调试模式 (生成详细报告)
easykiconverter convert bom -i my_project.xlsx -o ./output --debug

# 带进度条
easykiconverter convert bom -i bom.xlsx -o ./output --progress

# 使用自定义缓存目录和 2GB 磁盘缓存上限
easykiconverter convert component -c C12345 -o ./output --cache-dir /tmp/ekc-cache --cache-size-mb 2048

# 转换单个元器件
easykiconverter convert component -c C12345 -o ./output

# 批量转换
easykiconverter convert batch -i components.txt -o ./output

# 符号库转换：KiCad .kicad_sym → Altium SchLib
easykiconverter convert library -i device.kicad_sym -o ./output --target-format altium

# 多个输入符号库
easykiconverter convert library -i a.kicad_sym -i b.kicad_sym -o ./output --target-format kicad

# 导出 STEP 格式 3D 模型
easykiconverter convert bom -i my_project.xlsx -o ./output --3d-model --3d-model-format step

# 导出数据手册
easykiconverter convert bom -i my_project.xlsx -o ./output --datasheet

# 使用绝对路径引用 3D 模型
easykiconverter convert bom -i my_project.xlsx -o ./output --3d-model --3d-path-mode absolute

# 不覆盖已存在的文件
easykiconverter convert bom -i my_project.xlsx -o ./output --no-overwrite

# 仅导出缺失或已更改的文件（更新模式）
easykiconverter convert bom -i my_project.xlsx -o ./output --update-mode

# 弱网模式（超时翻倍、增加重试、降低并发）
easykiconverter convert bom -i my_project.xlsx -o ./output --weak-network

# 指定库描述文本
easykiconverter convert bom -i my_project.xlsx -o ./output --symbol-description "My Symbol Lib" --footprint-description "My Footprint Lib"

# 指定库名称
easykiconverter convert bom -i my_project.xlsx -o ./output --lib-name my_lib
```

## 架构说明

CLI 模块采用低耦合设计，包含以下组件：

- `CommandLineParser` - 命令行参数解析器
- `CliContext` - CLI 上下文，保存共享状态
- `CliPrinter` - CLI 输出工具
- `FileReader` - 文件读取工具
- `BaseConverter` - 转换器基类
- `BomConverter` - BOM 表转换器
- `ComponentConverter` - 单个元器件转换器
- `BatchConverter` - 批量转换器
- `CliConverter` - 主协调器
- `CompletionGenerator` - Shell 补全脚本生成器

## 机器调用与本地预检

使用 `easykiconverter capabilities --json` 查询目标的稳定 ID、可选产物、模型格式和写入模式。标记为 `experimental` 的目标仅表示已接入导出入口，不代表已经过目标 EDA 的实机兼容性验证。

```bash
easykiconverter capabilities --json
easykiconverter convert bom -i bom.xlsx -o ./output --dry-run --json
easykiconverter convert bom -i bom.xlsx -o ./output --3d-model --json > result.json
```

预检读取本地输入并检查已知输出路径，不下载数据、不创建输出目录、缓存或配置；需要上游数据才能判断的信息标记为 `not_checked`。实际导出的 JSON 模式在标准输出写入一个对象，日志和进度写入标准错误。结果包含 `schema_version`、整体状态、计数以及按元器件编号组织的产物状态、路径、诊断、`reason_code` 和 `retryable`。库目录型封装的路径表示库目录；它不一定是单个封装文件。

实际导出时，`--log-level` 控制项目日志和 Qt 日志级别，`--log-file` 将日志同时写入指定文件；
JSON 模式的人读状态和进度通过相同输出器发送，不受日志级别过滤，`--quiet` 可关闭这些状态和进度；
`--sync-logging` 使用同步控制台和显式文件输出；默认错误日志仍使用有界异步队列，显式路径与其相同时共用异步输出器。显式日志文件无法打开时，JSON 返回
`reason_code: log_file_error` 和退出码 4，普通 CLI 向标准错误报告并返回 1。日志刷新或关闭失败时，
JSON 返回 `log_write_error` 和退出码 4，并在 `export_result` 保留原始导出结果；取消和超时仍分别返回 130 和 124。能力查询不接受日志选项；`--dry-run` 即使指定日志选项也不创建日志文件。
Unix 系统不接受命名管道作为日志文件路径。

实际导出还会默认将 ERROR 和 FATAL 写入应用本地数据目录的 `logs/error.log`；该文件独立于 `--log-level`，并按大小滚动。默认错误日志不可用不会改变导出结果，诊断会发送到控制台。若 `--log-file` 指向同一路径，两个用途共用一个输出器：显式日志仍按配置级别写入，ERROR 和 FATAL 始终保留，避免重复记录；该文件保留受控导出和网络诊断，省略未验证的消息正文及进度原文。指定其他路径时仍使用常规日志格式，分享前请检查敏感信息。指向默认文件的硬链接别名会被拒绝，因为滚动后别名会继续指向旧文件。查找和分享方法见[常见问题](user/FAQ.md)。

日志预检会双向检查父子路径，也会保护默认日志的锁文件及滚动备份。例如，指定 `--json-report report.json` 时，`--log-file report.json/run.log` 会在创建目录前被拒绝。JSON 模式返回 `preflight_failed` 和退出码 2。自动生成的调试日志路径也会参与检查。

为保护输入和已有产物，预检会拒绝将显式日志指定为输入、实际配置文件或 JSON 报告，以及导出目录、实际或默认缓存目录的祖先或内部路径，也会拒绝具有多个硬链接的现有文件。预检只读配置文件获取缓存路径，并在比较前解析符号链接。若默认错误日志与本次任务路径重叠，程序会报告并停用默认输出，不会改写任务文件。

已存在的配置路径必须指向普通文件；目录、命名管道等特殊文件会在预检阶段被拒绝，避免读取时阻塞。

单件模式使用 `--component`；BOM 和列表模式使用 `--input`。混用这些输入选项会被拒绝，避免输入被静默忽略。

批量列表可通过 `-i -` 从标准输入读取 UTF-8，每个非空行填写一个编号。`input_diagnostics` 分别记录接收、接受、无效和重复数量；列表的无效项包含行号。`--strict-input` 发现无效编号时会在导出前失败。BOM 统计以编号候选单元格为单位；只有首行识别到 LCSC 或“立创编号”列时，才能识别该列的无效值；`counts_complete: false` 表示不能确认全部无效项。

```sh
printf 'C2994781\nwrong\nc2994781\n' | easykiconverter convert batch -i - -o ./output --dry-run --json
printf 'C2994781\n' | easykiconverter convert batch -i - -o ./output --offline --json > result.json
easykiconverter retry-plan --from-report result.json --json > retry-plan.json
```

`retry-plan` 仅读取报告，不执行导出。`retry_items` 列出可重试产物，`existing_outputs` 列出已成功或复用的产物；空重试列表不代表原任务全部成功。当前计划不会将原目录标记为安全，建议人工核对后使用新目录；旧报告缺少目标信息时返回 `insufficient_information`。仅完整重建的库不能用部分失败编号直接覆盖。

`in_place_strategy` 区分需要完整重建、增量操作需要人工核对和信息不足。`input_components` 只是原次任务的编号列表，不能证明包含已有库的全部内容；`replacement_scope: unknown` 表示无法确认原地写入的完整影响范围。

对于将 3D 模型嵌入封装输出的目标，成功模型的 `path` 指向包含它的已提交库或目录，而不是独立 STEP 文件。

模型 UUID 不存在时，3D 状态为 `skipped`，原因是 `no_model_uuid`，且不可重试。`--require symbol,footprint,3d` 可要求选中的产物必须成功或复用；例如缺少必需的 3D 模型时退出非零。`--offline` 禁止网络请求并使用已有缓存；`--no-symbol` 和 `--no-footprint` 可关闭默认启用的对应产物。`--timeout` 指定导出时限，单位为秒，0 表示不限制。

模型下载返回 HTTP 404 时使用 `http_not_found` 且不可重试；HTTP 429 使用 `http_rate_limited`，网络重试策略中的 500、502、503、504 使用 `http_server_error`，超时使用 `timeout`，这些临时错误标记为可重试。组件数据获取失败统一使用 `component_data_unavailable`，并根据同一策略设置 `retryable`。

JSON 模式退出码：0 成功（包括允许跳过），2 参数或预检失败，3 部分失败，4 全部失败，124 超时，130 取消。普通人读模式保留原有成功/失败退出码。对只能整体重建的目标，重试前应检查能力中的写入模式和现有库；不要假定可以只更新失败的单个元器件。

部分失败表示存在失败项，同时至少一个产物已生成或复用；即使唯一器件因缺少必需产物而计入 `failed_count`，也可能返回 3。

报告路径不能是符号链接，已有目标必须是普通文件，且父目录须已存在并可写。预检后文件系统状态仍可能发生变化；若报告最终写入失败，JSON 的 `status` 为 `report_failed`、退出码为 5，`export_status` 保留实际导出状态，`report` 包含报告错误，器件结果和计数保持不变。取消和超时仍分别返回 130 和 124。

每个产物的 `diagnostics` 数组包含该器件的非致命诊断；顶层 `stage_diagnostics` 按导出类型记录阶段级诊断。成功状态也可能包含告警。
