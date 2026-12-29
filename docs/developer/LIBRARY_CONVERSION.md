# 本地库转换矩阵

## 来源与关联

| 输入 | 范围 | 回调 ID | 解析边界 |
|---|---|---|---|
| KiCad .kicad_sym | 有限支持 | `kicad-symbol-lib` | 简化展开派生符号，忽略备用外形 |
| KiCad .kicad_mod / .pretty | 有限支持 | `kicad-footprint` | 独立封装或目录，含可读取的本地模型 |
| Altium SchLib | 有限支持 | `altium-schlib` | 符号与默认外形，PcbLib 暂无本地导入回调 |
| Xpedition HKP / Symbol | 有限支持 | `xpedition-hkp / xpedition-symbol` | 同批次文件按 PDB 引用关联 |
| CADSTAR ASCII | 有限支持 | `cadstar-ascii` | 按 Part 记录关联符号与封装 |
| P-CAD ASCII PCB | 有限支持 | `pcad-ascii-pcb` | 提取 Pattern，不转换整板 |

GUI 选择条目后和 CLI 读取文件后均使用 `LibraryConversionPlan`。独立符号和封装分别分配名称。只有来源指明关联时才建立 `ComponentIR`，同名不能证明关联。多个器件可引用同一定义。组合目标遇到未关联的混合输入会拒绝执行，请分开导出。HKP 单文件缺少配套定义时需检查诊断，不能据此认定焊盘完整。

## 目标与写入策略

| 目标 | 可用性 | 器件 | 多部件 | 本地模型 | 写入模式 |
|---|---|---|---|---|---|
| kicad | public | separate | limited | external_files | overwrite, append, update |
| altium | public | separate | limited | embedded_step | overwrite, append |
| xpedition | experimental | separate | limited | unsupported | overwrite |
| allegro | experimental | limited | limited | embedded_step | overwrite |
| pads | experimental | separate | limited | unsupported | overwrite |
| eagle | experimental | limited | limited | unsupported | overwrite |
| pcad | experimental | separate | limited | unsupported | overwrite |
| cadstar | experimental | limited | unsupported | unsupported | overwrite |
| orcad | experimental | unsupported | unsupported | unsupported | overwrite |
| librepcb | public | limited | unsupported | embedded_step | overwrite |
| horizon | public | limited | limited | embedded_step | overwrite |

以 `easykiconverter capabilities --json` 的 `targets[].library` 为准。所有目标接受独立符号，OrCAD 不导出封装。`separate` 表示分库输出，`limited` 表示只处理目标可表达的关联或单元。只有 KiCad 和 Altium 声明可重试。追加时复用已有同名 KiCad 封装，保留用户文件和模型，写入失败回滚当前事务。已经提交的其他库不会一起回滚。

## 几何与电气边界

- SchLib 按主体端、方向和长度求外部连接点。保留公共引脚及单元归属，读取文本、参数、基本几何和曲线。多外形使用默认模式，注意降级诊断和旧库字符编码。导出 Altium 默认 Passive，需保留电气类型时启用 `--preserve-altium-pin-types`。转 KiCad 时隐藏电源输入保持可见并提示，避免隐式全局连接。
- KiCad 钻孔长短轴、局部方向、偏移和镀铜分别保存。KiCad 和 Altium 支持显式槽向，CADSTAR 仅对长圆焊盘开放双轴槽孔。偏移仅支持 KiCad。自定义焊盘仅处理受支持的单多边形，无法可靠表达的形状或层组合会拒绝转换。
- 本地 KiCad 往返保留焊盘编号原文、闭合图元的填充和线宽，并分别保留封装与焊盘的阻焊和钢网开窗参数。含显式开窗参数的封装使用 KiCad 9 文件版本，区分零值和继承。其他目标遇到这些开窗字段或明确的闭合铜面样式时会在写库前拒绝转换。
- 在 GUI 启用三维模型并选择已有格式。KiCad 可写独立 WRL 和 STEP，嵌入目标使用 STEP。未启用时不新增引用。检查模型缺失诊断，单个封装可包含多次放置。
- Altium 库导出仅在启用时嵌入 STEP。本地 KiCad 模型保留封装原点、各次放置的独立偏移和旋转。存在非单位缩放时拒绝嵌入。Linux 已回读 PcbLib 记录，仍需在 Altium Designer 中验证实际落位。

## 验收范围

自动测试覆盖四向引脚、部件归属、焊盘回读、关联、模型位姿和失败回滚。CADSTAR 样本可输出 KiCad、Altium 和 CADSTAR。原样本的槽孔或长圆焊盘超出 Eagle 或 LibrePCB 当前范围，另用普通焊盘验证共享关联。Linux 上用 KiCad CLI 9.0.8 验证了符号升级和 SVG 输出，旧 SchLib 样本转换前后核对了 69 个符号和 347 个默认外形引脚。LibrePCB CLI 2.1.1 对 12 份测试库完成保存、检查和严格检查。CADSTAR 共享器件变体可打开，检查仍因焊盘间距、丝印间距警告和提示返回 1。尚未验证网表、制造结果、桌面应用、Horizon 官方工具及商业 EDA。
