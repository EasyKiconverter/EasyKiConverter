# KiCad 符号库输入

[English version](KICAD_SYMBOL_IMPORT_en.md)

当前功能支持 **KiCad 符号库（`.kicad_sym`）→ 统一 IR → 任意已支持输出**。这是已注册导入器输入，不是“任意输入格式”承诺；当前具备解析回调的注册导入器仅 `kicad-symbol-lib`。本能力覆盖符号库输入，不包含封装库（`.kicad_mod`）输入。

## 输入边界

```mermaid
flowchart LR
    File[".kicad_sym 符号库"] --> Detector[FormatDetector / ImporterRegistry]
    Detector --> Parser[KicadSymbolParser]
    Parser --> Model[KicadSymbolModel]
    Model --> Converter[KicadSymbolConverter]
    Converter --> IR[统一 IR SymbolComponentIR]
    IR --> Exporter["任意已支持 Exporter<br/>（kicad/altium/xpedition/…）"]
    Parser --> Diagnostics[ParseDiagnostics]
    Model --> Diagnostics
    Converter --> Diagnostics
    IR --> Diagnostics
```

解析链路只负责源语法到 IR 的映射；导出阶段通过 `SymbolExportStage` 的预构建 IR 直通写出，不重新解析源文件。坐标保持 KiCad 空间（Y 向上、mm），IR 标记 `preserveLogicalOrigin`，导出器不会再次按几何居中。

## 支持范围

### 符号与库结构

- `kicad_symbol_lib` 根节点、`version`、`generator` 与顶层 `symbol` 定义。
- 符号名、`in_bom` / `on_board`、`pin_names hide` / `pin_numbers hide`。
- 属性（`property`）：`Reference` 映射为位号前缀，`Footprint` 映射封装名（去掉库名前缀）并写入来源元数据，`Datasheet`、`LCSC Part`、`Description` / `ki_description` 映射到 IR 描述或来源元数据；其余属性保留名称、值、可见性、位置、字号与旋转。
- 重复符号名：保留首个定义，后续定义报错并跳过。

### 引脚

- 引脚名、编号、位置、长度、角度、电气类型、图形样式、隐藏标志。
- 角度按 KiCad 约定（指向主体）转换为 IR 的外指 `PinDirection`。
- 电气类型与样式的已知取值映射到 IR；无法一一对应的取值降级并写入警告。

### 图形

- 矩形（`rectangle`）、折线（`polyline`）、圆形（`circle`）、圆弧（`arc`）、文本（`text`）。
- 描边宽度、描边样式、填充标志按源字段映射；未知描边/填充取值降级并写入警告。

### 多部件与子单元

- `symbol` 下按 `unit_1`…`unit_N` 划分子单元；`unit_0` 视为多部件公共单元。
- 部件数取子单元编号上界（至少为 1）；公共单元内容写入部件 1。
- 替代外形样式（`body_style` ≠ 1，例如 De Morgan）不导入，写入警告并跳过该子单元内容。

### 派生符号（`extends`）策略

当前为**简化展开**，不是完整的 KiCad `extends` 语义还原：

1. 在同一库内查找父符号；找不到时按独立符号导入，并写入警告。
2. 找到父符号时：先写入父符号属性与图形，再叠加子符号属性与图形；部件数取两者上界。
3. 父符号自身也是派生符号时不再向上传递，并写入警告。
4. 上述展开都会写入“简化展开、未完整还原派生语义”的警告，便于用户在目标 EDA 中复核。

## 诊断行为（失败不吞错）

- 空文件、缺少 `kicad_symbol_lib` 根节点、括号不匹配、缺少名称的符号、重复符号名均产生 **Error** 诊断。
- 非法数值（`version`、坐标、长度等）拒绝伪装成 0，保留已解析部分并写入字段级诊断。
- 未知库级节点、未知图元、未知电气类型/样式/填充取值写入 **Warning**，并说明跳过或降级原因。
- 诊断携带文件路径、实体名和行号；CLI 与 GUI 均原样展示，不静默丢弃。
- 符号内字段级诊断按符号归属记录（符号名 → 该符号的错误/警告），解析期间确定性归属，不按行号猜测。
- 单文件导入失败不影响同批次其他文件；全部失败时 CLI 返回 `import_failed`。
- **部分恢复契约**：单文件存在 Error 诊断时，该文件解析出的符号仍保留在结果中供导出（含受错误影响的符号），错误诊断随结果逐条上报（CLI JSON `diagnostics`、GUI 诊断区）；调用方应在导出前复核诊断，不将“可导出”理解为“无错误”。GUI 导入结果默认不选中含 Error 诊断的符号，用户可主动勾选后导出；CLI `convert library` 行为不变（仍导出全部导入符号，导出前复核诊断）。

## CLI 使用

```text
easykiconverter convert library -i device.kicad_sym -o ./output --target-format altium
easykiconverter convert library -i a.kicad_sym -i b.kicad_sym -o ./output --target-format kicad
```

- `-i` / `--input` 可重复，指定多个输入库文件；当前仅符号库输入。
- `--target-format` 选择输出目标（`kicad`/`altium`/`xpedition`/`allegro`/`pads`/`eagle`/`pcad`/`cadstar`/`orcad`/`librepcb`/`horizon`）。
- 该子命令导出符号库（`exportSymbol`），不导出封装库、3D 或预览图。
- 标准输出打印诊断与进度；JSON 结果包含 `imported_count`、`diagnostics`、`status` 等字段。

## GUI 使用

1. 在主窗口的**符号库导入**卡片中选择输入格式（当前仅 KiCad 符号库）。
2. 点击导入并选择一个或多个 `.kicad_sym` 文件。
3. 导入结果列表显示每个文件的成功/失败、符号数量与诊断。
4. 含 Error 诊断的符号默认不选中（原因见其归属诊断），无错误符号默认选中；可主动勾选任意符号后，再按既有导出流程选择目标格式并导出。
5. 输入格式选择会按稳定 ID 持久化，下次启动自动恢复。

## 明确限制

- 仅支持符号库输入；封装库（`.kicad_mod`）输入未实现。
- 派生符号为简化展开，不完整还原 KiCad `extends` / 覆盖语义。
- 替代外形样式（De Morgan 等）不导入。
- `xpedition-hkp`、`xpedition-symbol`、`cadstar-ascii`、`pcad-s-expression` 已注册探测器，但**尚无解析回调**，导入时诊断“尚未支持解析”。
- 自动化测试已验证解析、IR 映射、往返与诊断行为；**未**在商业/原生 KiCad 实机中做打开与回读验证。
- 不承诺 100% 无损转换；目标格式无法表达的内容由导出诊断报告。

## 验证来源与测试

| 证据 | 说明 |
| --- | --- |
| `tests/unit/test_kicad_symbol_parser.cpp` | 黄金库解析、多部件、派生展开、非法输入与往返 |
| `tests/unit/test_library_import_service.cpp` | `LibraryImportService` 单文件/批量导入与失败诊断 |
| `tests/unit/test_cli_converters.cpp` | `convert library` 端到端与 JSON 结果 |
| `tests/unit/test_import_source_model.cpp` | GUI 输入目标选择模型 |
| `tests/unit/test_library_import_viewmodel.cpp` | 导入视图模型与符号选中 |
| `tests/ui/tst_LibraryImportCard.qml` | 导入卡片 UI 回归 |
| `tests/golden/kicad/*.kicad_sym` | 本地黄金样本，不访问网络 |

测试不访问网络，也不依赖用户安装的 KiCad。能力台账见 [`eda-capabilities.json`](ai-development/eda-capabilities.json) 中的 `kicad-symbol-lib` 条目。
