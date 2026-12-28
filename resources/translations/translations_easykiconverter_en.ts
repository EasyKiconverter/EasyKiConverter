<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE TS>
<TS version="2.1" language="en_US">
<context>
    <name>CliConverter</name>
    <message>
        <location filename="../../src/utils/cli/FileReader.cpp" line="22"/>
        <location filename="../../src/utils/cli/FileReader.cpp" line="41"/>
        <source>输入文件不存在: %1</source>
        <translation>Input file does not exist: %1</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/BomConverter.cpp" line="27"/>
        <location filename="../../src/utils/cli/FileReader.cpp" line="31"/>
        <source>BOM 表中没有找到有效的元器件编号</source>
        <translation>No valid component IDs found in BOM file</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/FileReader.cpp" line="47"/>
        <source>无法打开输入文件: %1</source>
        <translation>Cannot open input file: %1</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/BomConverter.cpp" line="15"/>
        <source>开始转换 BOM 表...</source>
        <translation>Starting BOM conversion...</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/BaseConverter.cpp" line="31"/>
        <source>找到 %1 个元器件</source>
        <translation>Found %1 component(s)</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/BaseConverter.cpp" line="45"/>
        <location filename="../../src/utils/cli/ComponentConverter.cpp" line="59"/>
        <source>预加载完成，开始导出...</source>
        <translation>Preload completed, starting export...</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/BaseConverter.cpp" line="49"/>
        <source>
转换完成: 成功 %1, 失败 %2</source>
        <translation>
Conversion completed: %1 succeeded, %2 failed</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/BaseConverter.cpp" line="58"/>
        <source>预加载完成: 成功 %1, 失败 %2</source>
        <translation>Preload completed: %1 succeeded, %2 failed</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/BaseConverter.cpp" line="71"/>
        <source>导出诊断: %1</source>
        <translation>Export diagnostics: %1</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/ComponentConverter.cpp" line="16"/>
        <source>开始转换单个元器件...</source>
        <translation>Starting single component conversion...</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/ComponentConverter.cpp" line="20"/>
        <source>未指定元器件编号</source>
        <translation>No component ID specified</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/ComponentConverter.cpp" line="25"/>
        <source>元器件编号格式无效: %1</source>
        <translation>Invalid component ID format: %1</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/ComponentConverter.cpp" line="29"/>
        <source>元器件编号: %1</source>
        <translation>Component ID: %1</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/ComponentConverter.cpp" line="73"/>
        <source>转换完成: 成功 %1, 失败 %2</source>
        <translation>Conversion completed: %1 succeeded, %2 failed</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/BatchConverter.cpp" line="15"/>
        <source>开始批量转换...</source>
        <translation>Starting batch conversion...</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/BatchConverter.cpp" line="27"/>
        <source>元器件列表文件为空</source>
        <translation>Component list file is empty</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/CliConverter.cpp" line="31"/>
        <source>未知的 CLI 模式</source>
        <translation>Unknown CLI mode</translation>
    </message>
    <message>
        <location filename="../../src/utils/cli/CliConverter.cpp" line="45"/>
        <source>未知错误</source>
        <translation>Unknown error</translation>
    </message>
</context>
<context>
    <name>CommandLineParser</name>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="333"/>
        <source>无效的日志级别: %1（有效值: %2）</source>
        <translation>Invalid log level: %1 (valid values: %2)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="344"/>
        <source>无效的语言设置: %1（有效值: %2）</source>
        <translation>Invalid language setting: %1 (valid values: %2)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="355"/>
        <source>无效的主题设置: %1（有效值: %2）</source>
        <translation>Invalid theme setting: %1 (valid values: %2)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="363"/>
        <source>缓存目录不能为空</source>
        <translation>Cache directory cannot be empty</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="371"/>
        <source>磁盘缓存大小必须是大于 0 的整数（单位: MB）</source>
        <translation>Disk cache size must be an integer greater than 0 (unit: MB)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="380"/>
        <source>无效的 3D 模型格式: %1（有效值: %2）</source>
        <translation>Invalid 3D model format: %1 (valid values: %2)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="390"/>
        <source>无效的 3D 模型路径模式: %1（有效值: %2）</source>
        <translation>Invalid 3D model path mode: %1 (valid values: %2)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="396"/>
        <source>CLI 模式必须指定输出目录 (-o/--output)</source>
        <translation>CLI mode requires output directory (-o/--output)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="400"/>
        <source>BOM 表转换必须指定输入文件 (-i/--input)</source>
        <translation>BOM conversion requires input file (-i/--input)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="405"/>
        <source>单个元器件转换必须指定 LCSC 编号 (-c/--component)</source>
        <translation>Single component conversion requires LCSC ID (-c/--component)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="409"/>
        <source>批量转换必须指定输入文件 (-i/--input)</source>
        <translation>Batch conversion requires input file (-i/--input)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="532"/>
        <source>EasyKiConverter CLI 模式</source>
        <translation>EasyKiConverter CLI Mode</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="533"/>
        <source>用法:</source>
        <translation>Usage:</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="534"/>
        <source>&lt;子命令&gt; [选项]</source>
        <translation>&lt;subcommand&gt; [options]</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="536"/>
        <source>子命令:</source>
        <translation>Subcommands:</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="537"/>
        <source>转换 BOM 表文件</source>
        <translation>Convert BOM file</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="538"/>
        <source>转换单个元器件（通过 LCSC 编号）</source>
        <translation>Convert single component (by LCSC ID)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="541"/>
        <source>批量转换元器件（通过元器件列表文件）</source>
        <translation>Batch convert components (from component list file)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="542"/>
        <source>选项:</source>
        <translation>Options:</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="544"/>
        <source>输入文件路径（BOM 表或元器件列表文件）</source>
        <translation>Input file path (BOM or component list file)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="545"/>
        <source>输出目录路径（必需）</source>
        <translation>Output directory path (required)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="548"/>
        <source>导出库名称（默认: EasyKiConverter）</source>
        <translation>Export library name (default: EasyKiConverter)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="549"/>
        <source>LCSC 元器件编号</source>
        <translation>LCSC component ID</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="552"/>
        <source>导出符号库（默认: true）</source>
        <translation>Export symbol library (default: true)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="554"/>
        <source>导出封装库（默认: true）</source>
        <translation>Export footprint library (default: true)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="555"/>
        <source>导出 3D 模型</source>
        <translation>Export 3D models</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="557"/>
        <source>3D 模型格式（wrl/step/both，默认: wrl）</source>
        <translation>3D model format (wrl/step/both, default: wrl)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="558"/>
        <source>导出数据手册</source>
        <translation>Export datasheets</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="559"/>
        <source>导出预览图</source>
        <translation>Export preview images</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="560"/>
        <source>设置磁盘缓存目录</source>
        <translation>Set disk cache directory</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="563"/>
        <source>设置磁盘缓存大小限制 (MB)</source>
        <translation>Set disk cache size limit (MB)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="564"/>
        <source>显示进度条</source>
        <translation>Show progress bar</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="565"/>
        <source>安静模式，减少输出</source>
        <translation>Quiet mode, reduce output</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="568"/>
        <source>启用弱网模式（超时翻倍、增加重试、降低并发）</source>
        <translation>Enable weak-network mode (double timeouts, more retries, lower concurrency)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="570"/>
        <source>更新模式（仅导出缺失或已更改的文件）</source>
        <translation>Update mode (export only missing or changed files)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="572"/>
        <source>3D 模型路径模式（relative/absolute，默认: relative）</source>
        <translation>3D model path mode (relative/absolute, default: relative)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="575"/>
        <source>不覆盖已存在的文件（默认: 覆盖）</source>
        <translation>Do not overwrite existing files (default: overwrite)</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="576"/>
        <source>符号库描述文本</source>
        <translation>Symbol library description</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="578"/>
        <source>封装库描述文本</source>
        <translation>Footprint library description</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="580"/>
        <source>示例:</source>
        <translation>Examples:</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="581"/>
        <source>转换 BOM 表</source>
        <translation>Convert BOM file</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="583"/>
        <source>转换单个元器件</source>
        <translation>Convert single component</translation>
    </message>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="585"/>
        <source>批量转换</source>
        <translation>Batch convert</translation>
    </message>
</context>
<context>
    <name>ComponentListCard</name>
    <message>
        <source>全部 (%1)</source>
        <translation type="vanished">All (%1)</translation>
    </message>
    <message>
        <source>验证中 (%1)</source>
        <translation type="vanished">Validating (%1)</translation>
    </message>
    <message>
        <source>有效 (%1)</source>
        <translation type="vanished">Valid (%1)</translation>
    </message>
    <message>
        <source>无效 (%1)</source>
        <translation type="vanished">Invalid (%1)</translation>
    </message>
    <message>
        <source>无预览图</source>
        <translation type="vanished">No Preview</translation>
    </message>
</context>
<context>
    <name>ComponentListItem</name>
    <message>
        <source>已复制 ID</source>
        <translation type="vanished">ID Copied</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentListItem.qml" line="191"/>
        <source>已复制</source>
        <translation>Copied</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentListItem.qml" line="544"/>
        <source>编辑元器件描述</source>
        <translation>Edit Component Description</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentListItem.qml" line="487"/>
        <source>正在导出...</source>
        <translation>Exporting...</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentListItem.qml" line="489"/>
        <source>导出完成</source>
        <translation>Export Complete</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentListItem.qml" line="491"/>
        <source>导出失败</source>
        <translation>Export Failed</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentListItem.qml" line="496"/>
        <source>正在验证 CAD 数据...</source>
        <translation>Validating CAD data...</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentListItem.qml" line="498"/>
        <source>正在获取预览图...</source>
        <translation>Fetching preview...</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentListItem.qml" line="500"/>
        <source>验证失败</source>
        <translation>Validation Failed</translation>
    </message>
</context>
<context>
    <name>ComponentListViewModel</name>
    <message>
        <location filename="../../src/ui/viewmodels/ComponentListDataCoordinator.cpp" line="81"/>
        <source>元器件不存在（404）</source>
        <translation>Component not found (404)</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/ComponentListDataCoordinator.cpp" line="94"/>
        <source>预览图获取超时（网络不稳定）</source>
        <translation>Preview image fetch timeout (unstable network)</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/ComponentListDataCoordinator.cpp" line="97"/>
        <source>预览图不存在</source>
        <translation>Preview image not found</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/ComponentListDataCoordinator.cpp" line="100"/>
        <source>预览图获取被拒绝</source>
        <translation>Preview image access denied</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/ComponentListDataCoordinator.cpp" line="103"/>
        <source>预览图获取失败</source>
        <translation>Preview image fetch failed</translation>
    </message>
</context>
<context>
    <name>ComponentPreviewPopup</name>
    <message>
        <location filename="../../src/ui/qml/components/ComponentPreviewPopup.qml" line="314"/>
        <source>无预览图</source>
        <translation>No Preview</translation>
    </message>
</context>
<context>
    <name>ComponentToolbar</name>
    <message>
        <location filename="../../src/ui/qml/components/ComponentToolbar.qml" line="159"/>
        <source>全部 (%1)</source>
        <translation>All (%1)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentToolbar.qml" line="180"/>
        <source>验证中 (%1)</source>
        <translation>Validating (%1)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentToolbar.qml" line="205"/>
        <source>有效 (%1)</source>
        <translation>Valid (%1)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentToolbar.qml" line="230"/>
        <source>无效 (%1)</source>
        <translation>Invalid (%1)</translation>
    </message>
</context>
<context>
    <name>ConfirmDialog</name>
    <message>
        <location filename="../../src/ui/qml/components/ConfirmDialog.qml" line="30"/>
        <source>退出确认</source>
        <translation>Exit Confirmation</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ConfirmDialog.qml" line="31"/>
        <source>转换正在进行中。退出将取消当前转换，已导出的文件会保留。确定要退出吗？</source>
        <translation>Conversion is in progress. Exiting will cancel the current conversion, but exported files will be preserved. Are you sure you want to exit?</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ConfirmDialog.qml" line="33"/>
        <source>确定</source>
        <translation>OK</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ConfirmDialog.qml" line="34"/>
        <source>取消</source>
        <translation>Cancel</translation>
    </message>
</context>
<context>
    <name>DescriptionEditDialog</name>
    <message>
        <location filename="../../src/ui/qml/components/DescriptionEditDialog.qml" line="14"/>
        <source>元器件描述</source>
        <translation>Component Description</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/DescriptionEditDialog.qml" line="15"/>
        <source>编辑当前元器件导出到符号和封装中的描述。</source>
        <translation>Edit the description exported to symbol and footprint for this component.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/DescriptionEditDialog.qml" line="30"/>
        <source>留空则不导出描述</source>
        <translation>Leave empty to skip description export</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/DescriptionEditDialog.qml" line="44"/>
        <source>取消</source>
        <translation>Cancel</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/DescriptionEditDialog.qml" line="55"/>
        <source>保存</source>
        <translation>Save</translation>
    </message>
</context>
<context>
    <name>EasyKiConverter::ComponentListViewModel</name>
    <message>
        <source>元器件不存在（404）</source>
        <translation type="obsolete">Component not found (404)</translation>
    </message>
    <message>
        <source>预览图获取超时（网络不稳定）</source>
        <translation type="obsolete">Preview image fetch timeout (unstable network)</translation>
    </message>
    <message>
        <source>预览图不存在</source>
        <translation type="obsolete">Preview image not found</translation>
    </message>
    <message>
        <source>预览图获取被拒绝</source>
        <translation type="obsolete">Preview image access denied</translation>
    </message>
    <message>
        <source>预览图获取失败</source>
        <translation type="obsolete">Preview image fetch failed</translation>
    </message>
</context>
<context>
    <name>EasyKiConverter::SystemTrayManager</name>
    <message>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="73"/>
        <source>EasyKiConverter - LCSC 转换工具</source>
        <translation>EasyKiConverter - LCSC Converter</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="94"/>
        <source>显示窗口</source>
        <translation>Show Window</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="101"/>
        <source>退出</source>
        <translation>Exit</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="141"/>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="163"/>
        <source>导出完成</source>
        <translation>Export Complete</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="150"/>
        <source>导出失败：%1 个元器件全部失败</source>
        <translation>Export failed: all %1 components failed</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="153"/>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="155"/>
        <source>成功 %1 个，失败 %2 个</source>
        <translation>Success: %1, failed: %2</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="159"/>
        <source>
输出：符号 %1 · 封装 %2 · 3D %3</source>
        <translation>
Output: Symbols %1 · Footprints %2 · 3D %3</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="166"/>
        <source>成功导出 1 个元器件</source>
        <translation>Successfully exported 1 component</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="168"/>
        <source>成功导出 %1 个元器件</source>
        <translation>Successfully exported %1 components</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="172"/>
        <source>输出：符号 %1 · 封装 %2 · 3D %3</source>
        <translation>Output: Symbols %1 · Footprints %2 · 3D %3</translation>
    </message>
    <message>
        <location filename="../../src/ui/viewmodels/SystemTrayManager.cpp" line="175"/>
        <source>耗时：%1</source>
        <translation>Duration: %1</translation>
    </message>
</context>
<context>
    <name>ExitDialog</name>
    <message>
        <location filename="../../src/ui/qml/components/ExitDialog.qml" line="68"/>
        <source>关闭程序</source>
        <translation>Close Program</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExitDialog.qml" line="69"/>
        <source>您可以选择最小化到系统托盘以保持后台运行，或者完全退出程序。</source>
        <translation>You can choose to minimize to the system tray to keep running in the background, or completely exit the program.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExitDialog.qml" line="39"/>
        <source>最小化到托盘</source>
        <translation>Minimize to Tray</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExitDialog.qml" line="49"/>
        <source>退出程序</source>
        <translation>Exit Program</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExitDialog.qml" line="59"/>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="65"/>
        <source>取消</source>
        <translation>Cancel</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExitDialog.qml" line="118"/>
        <source>记住我的选择</source>
        <translation>Remember my choice</translation>
    </message>
</context>
<context>
    <name>ExportResultsCard</name>
    <message>
        <location filename="../../src/ui/qml/components/ExportResultsCard.qml" line="42"/>
        <source>绿色：已导出  蓝色：使用缓存或保留已有文件  红色：失败  黄色：等待、已解析、处理中或已跳过</source>
        <translation>Green: exported  Blue: cached or existing file  Red: failed  Yellow: waiting, parsed, processing or skipped</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportResultsCard.qml" line="110"/>
        <source>全部 (%1)</source>
        <translation>All (%1)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportResultsCard.qml" line="138"/>
        <source>导出中 (%1)</source>
        <translation>Exporting (%1)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportResultsCard.qml" line="166"/>
        <source>成功 (%1)</source>
        <translation>Success (%1)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportResultsCard.qml" line="194"/>
        <source>失败 (%1)</source>
        <translation>Failed (%1)</translation>
    </message>
</context>
<context>
    <name>LanguageManager</name>
    <message>
        <source>语言设置</source>
        <translation type="vanished">Language Settings</translation>
    </message>
    <message>
        <source>跟随系统</source>
        <translation type="vanished">System Default</translation>
    </message>
    <message>
        <source>简体中文</source>
        <translation type="vanished">Simplified Chinese</translation>
    </message>
    <message>
        <source>English</source>
        <translation type="vanished">English</translation>
    </message>
    <message>
        <source>语言切换将在重启后完全生效</source>
        <translation type="vanished">Language changes will take full effect after restart</translation>
    </message>
</context>
<context>
    <name>CacheDirectoryErrors</name>
    <message><source>缓存目录不能为空</source><translation>Cache directory cannot be empty</translation></message>
    <message><source>缓存目录必须使用绝对路径</source><translation>Cache directory must be an absolute path</translation></message>
    <message><source>缓存目录不能包含符号链接路径分量</source><translation>Cache directory cannot contain symbolic-link path components</translation></message>
    <message><source>不能选择文件系统根目录或用户主目录</source><translation>The filesystem root or home directory cannot be selected</translation></message>
    <message><source>缓存路径必须是目录</source><translation>Cache path must be a directory</translation></message>
    <message><source>缓存目录必须为空，或已经包含 EasyKiConverter 所有权标记</source><translation>Cache directory must be empty or contain a valid EasyKiConverter ownership marker</translation></message>
    <message><source>迁移失败</source><translation>Cache migration failed</translation></message>
    <message><source>无法创建缓存目录：%1</source><translation>Unable to create cache directory: %1</translation></message>
    <message><source>缓存目录不是空目录且无法验证所有权：%1</source><translation>Cache directory is non-empty and ownership cannot be verified: %1</translation></message>
    <message><source>无法写入缓存所有权标记：%1</source><translation>Unable to write the cache ownership marker: %1</translation></message>
    <message><source>无法升级旧缓存元数据：%1</source><translation>Unable to upgrade legacy cache metadata: %1</translation></message>
    <message><source>缓存根目录没有有效所有权标记</source><translation>Cache root has no valid ownership marker</translation></message>
    <message><source>无法创建三维模型缓存目录：%1</source><translation>Unable to create the 3D model cache directory: %1</translation></message>
    <message><source>三维模型缓存目录不是空目录且无法验证所有权：%1</source><translation>3D model cache directory is non-empty and ownership cannot be verified: %1</translation></message>
    <message><source>缓存迁移目标已存在同名文件：%1</source><translation>The cache migration target already contains a file with the same name: %1</translation></message>
    <message><source>缓存迁移目标已存在同名三维模型：%1</source><translation>The cache migration target already contains a 3D model with the same name: %1</translation></message>
    <message><source>缓存迁移遇到无法验证的组件内容：%1</source><translation>Cache migration found unverifiable component content: %1</translation></message>
    <message><source>旧缓存目录包含无法验证归属的数据，源目录已保留：%1</source><translation>The legacy cache contains data with unverifiable ownership; the source directory was preserved: %1</translation></message>
    <message><source>缓存迁移目标没有有效所有权标记：%1</source><translation>The cache migration target has no valid ownership marker: %1</translation></message>
    <message><source>缓存迁移目标包含未托管目录：%1</source><translation>The cache migration target contains an unmanaged directory: %1</translation></message>
    <message><source>无法创建缓存迁移目标目录：%1</source><translation>Unable to create the cache migration target directory: %1</translation></message>
    <message><source>无法创建缓存迁移目录：%1</source><translation>Unable to create the cache migration directory: %1</translation></message>
    <message><source>无法迁移缓存文件：%1</source><translation>Unable to migrate cache file: %1</translation></message>
    <message><source>缓存迁移失败，源目录已保留：%1</source><translation>Cache migration failed; the source directory was preserved: %1</translation></message>
    <message><source>缓存目录切换失败，请检查日志获取详细原因。</source><translation>Unable to change the cache directory. Check the log for details.</translation></message>
</context>
<context>
    <name>Main</name>
    <message>
        <location filename="../../src/ui/qml/Main.qml" line="21"/>
        <source>EasyKiConverter - 元器件转换工具</source>
        <translation>EasyKiConverter - Component Converter</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/Main.qml" line="37"/>
        <source>确认退出</source>
        <translation>Confirm Exit</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/Main.qml" line="38"/>
        <source>转换正在进行中。退出将取消当前转换，已导出的文件会保留。确定要退出吗？</source>
        <translation>Conversion is in progress. Exiting will cancel the current conversion, but exported files will be preserved. Are you sure you want to exit?</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/Main.qml" line="39"/>
        <source>强制退出</source>
        <translation>Force Exit</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/Main.qml" line="40"/>
        <source>继续转换</source>
        <translation>Continue</translation>
    </message>
</context>
<context>
    <name>MainWindow</name>
    <message>
        <source>请检查网络连接后重试。</source>
        <translation>Check your network connection and try again.</translation>
    </message>
    <message>
        <source>取消下载</source>
        <translation>Cancel download</translation>
    </message>
    <message>
        <source>打开文件夹</source>
        <translation>Open folder</translation>
    </message>
    <message>
        <source>正在下载 %1 / %2 MiB</source>
        <translation>Downloading %1 / %2 MiB</translation>
    </message>
    <message>
        <source>文件大小和 SHA-256 校验通过。请自行确认发布者后安装。</source>
        <translation>Size and SHA-256 match. Verify the publisher before installing.</translation>
    </message>
    <message>
        <source>下载来源或文件校验异常，已丢弃文件。</source>
        <translation>Source or integrity check failed. File discarded.</translation>
    </message>
    <message>
        <source>下载中断，请检查网络后重试。</source>
        <translation>Download interrupted. Check your connection and retry.</translation>
    </message>
    <message>
        <source>无法保存，请检查下载目录和可用空间。</source>
        <translation>Cannot save. Check your Downloads folder and available space.</translation>
    </message>
    <message>
        <source>下载已取消，可重新下载。</source>
        <translation>Download cancelled. You can start again.</translation>
    </message>
    <message>
        <source>默认所有引脚为 Passive；开启后保留源电气类型用于 ERC，源数据错误可能影响检查结果</source>
        <translation>Pins are passive by default. Preserving source types enables ERC but inaccurate source data can affect results.</translation>
    </message>

    <message>
        <source>保留引脚电气类型</source>
        <translation>Preserve pin electrical types</translation>
    </message>

    <message>
        <location filename="../../src/ui/qml/MainWindow.qml" line="182"/>
        <source>选择 BOM 文件</source>
        <translation>Select BOM File</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/HeaderSection.qml" line="26"/>
        <source>将嘉立创EDA元器件转换为KiCad格式</source>
        <translation>Convert LCSC EDA Components to KiCad Format</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentInputCard.qml" line="10"/>
        <source>添加元器件</source>
        <translation>Add Component</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentInputCard.qml" line="18"/>
        <location filename="../../src/ui/qml/MainWindow.qml" line="485"/>
        <source>输入LCSC元件编号 (例如: C2040)</source>
        <translation>Enter LCSC Component ID (e.g., C2040)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentInputCard.qml" line="52"/>
        <location filename="../../src/ui/qml/MainWindow.qml" line="519"/>
        <source>添加</source>
        <translation>Add</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentInputCard.qml" line="63"/>
        <location filename="../../src/ui/qml/MainWindow.qml" line="531"/>
        <source>粘贴</source>
        <translation>Paste</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/BomImportCard.qml" line="14"/>
        <source>导入BOM文件</source>
        <translation>Import BOM File</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/BomImportCard.qml" line="19"/>
        <source>选择BOM文件</source>
        <translation>Select BOM File</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/BomImportCard.qml" line="44"/>
        <source>客户端弱网络适配</source>
        <translation>Client Weak Network Adaptation</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/BomImportCard.qml" line="53"/>
        <source>仅影响本机网络请求策略，不代表服务器限流；开启后会使用更保守的并发、超时和重试配置</source>
        <translation>Only affects local network request policy, does not represent server rate limiting; when enabled, more conservative concurrency, timeout, and retry settings will be used</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/BomImportCard.qml" line="95"/>
        <source>导入 BOM 前可先开启，验证和预览图加载也会使用该策略</source>
        <translation>Can be enabled before importing BOM, verification and preview image loading will also use this policy</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentListCard.qml" line="22"/>
        <source>元器件列表</source>
        <translation>Component List</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentToolbar.qml" line="85"/>
        <source>共 %1 个元器件</source>
        <translation>Total %1 Components</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentToolbar.qml" line="256"/>
        <source>搜索元器件...</source>
        <translation>Search Components...</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentToolbar.qml" line="328"/>
        <source>重试所有</source>
        <translation>Retry All</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentToolbar.qml" line="377"/>
        <source>复制所有编号</source>
        <translation>Copy All IDs</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentToolbar.qml" line="402"/>
        <source>已复制所有编号</source>
        <translation>All IDs Copied</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ComponentToolbar.qml" line="409"/>
        <source>清空列表</source>
        <translation>Clear List</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="19"/>
        <location filename="../../src/ui/qml/components/SidebarPanel.qml" line="144"/>
        <source>导出设置</source>
        <translation>Settings</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="28"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="23"/>
        <source>目标格式</source>
        <translation>Target Format</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="92"/>
        <source>.kicad_sym / .kicad_mod</source>
        <translation>.kicad_sym / .kicad_mod</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="94"/>
        <source>.SchLib / .PcbLib</source>
        <translation>.SchLib / .PcbLib</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/TargetFormatSelector.qml" line="17"/>
        <source>.pool Horizon EDA source library</source>
        <translation>.pool Horizon EDA source library</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/TargetFormatSelector.qml" line="17"/>
        <source>Horizon EDA 原生 Pool：导出后自动更新官方索引并注册到 Horizon；已运行的 Horizon 需要重新加载或重启。</source>
        <translation>Horizon EDA native Pool: the official index is updated and the Pool is registered automatically; a running Horizon instance must reload or restart.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="96"/>
        <source>_Symbols.zip / _Footprints.zip</source>
        <translation>_Symbols.zip / _Footprints.zip</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="98"/>
        <source>.c/.p/.d 符号、器件和 PCB 封装</source>
        <translation>.c/.p/.d symbols, parts and PCB footprints</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="100"/>
        <source>.lbr 符号、封装和器件</source>
        <translation>.lbr symbols, packages and devices</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="102"/>
        <source>.lia 原理图和 PCB 库</source>
        <translation>.lia schematic and PCB libraries</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="104"/>
        <source>.lib 符号、封装和器件</source>
        <translation>.lib symbols, packages and parts</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="106"/>
        <source>符号、封装导入包和 3D 数据</source>
        <translation>Symbol, Footprint Import Package and 3D data</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="108"/>
        <source>OrCAD XML 符号库（封装名称关联）</source>
        <translation>OrCAD XML symbol library (footprint-name association)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="172"/>
        <source>OrCAD Capture XML 只保存符号和封装名称关联，PCB 封装几何需要单独导出</source>
        <translation>OrCAD Capture XML stores symbols and footprint-name associations only; PCB geometry must be exported separately</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="177"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="111"/>
        <source>输出路径</source>
        <translation>Path</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="196"/>
        <location filename="../../src/ui/qml/MainWindow.qml" line="191"/>
        <source>选择输出目录</source>
        <translation>Select Output Directory</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="208"/>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="303"/>
        <source>浏览</source>
        <translation>Browse</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="225"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="123"/>
        <source>库名称</source>
        <translation>Library Name</translation>
    </message>
    <message>
        <source>输入库名称 (例如: MyLibrary)</source>
        <translation type="vanished">Enter Library Name (e.g., MyLibrary)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="163"/>
        <source>基础配置</source>
        <translation>Basic Configuration</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="241"/>
        <source>输入库名称</source>
        <translation>Library Name</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="257"/>
        <source>缓存配置</source>
        <translation>Cache Settings</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="271"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="133"/>
        <source>缓存目录</source>
        <translation>Cache Directory</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="291"/>
        <source>默认缓存目录</source>
        <translation>Default Cache Directory</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="320"/>
        <source>磁盘缓存上限 (MB)</source>
        <translation>Disk Cache Limit (MB)</translation>
    </message>
    <message>
        <source>库描述</source>
        <translation type="vanished">Library Description</translation>
    </message>
    <message>
        <source>符号库描述 (sym-lib-table)</source>
        <translation type="vanished">Symbol Library Description (sym-lib-table)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/KiCadSettingsCard.qml" line="201"/>
        <source>输入符号库描述</source>
        <translation>Enter Symbol Library Description</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/KiCadSettingsCard.qml" line="20"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="149"/>
        <source>符号库</source>
        <translation>Symbols</translation>
    </message>
    <message>
        <source>封装库描述 (fp-lib-table)</source>
        <translation type="vanished">Footprint Library Description (fp-lib-table)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/KiCadSettingsCard.qml" line="234"/>
        <source>输入封装库描述</source>
        <translation>Enter Footprint Library Description</translation>
    </message>
    <message>
        <source>关键词</source>
        <translation type="vanished">Keywords</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/KiCadSettingsCard.qml" line="31"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="159"/>
        <source>封装库</source>
        <translation>Footprints</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="364"/>
        <source>导出选项</source>
        <translation>Export Options</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="364"/>
        <source> 设置</source>
        <translation> Settings</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="446"/>
        <source>通用选项</source>
        <translation>General Options</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="454"/>
        <source>导出元件预览图</source>
        <translation>Export Previews</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="464"/>
        <source>导出元件数据手册</source>
        <translation>Export Datasheets</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="475"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="659"/>
        <source>导出模式</source>
        <translation>Export Mode</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="483"/>
        <source>追加模式</source>
        <translation>Append Mode</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="520"/>
        <source>更新模式</source>
        <translation>Update Mode</translation>
    </message>
    <message>
        <source>调试模式</source>
        <translation type="vanished">Debug Mode</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="692"/>
        <source>追加</source>
        <translation>Append</translation>
    </message>
    <message>
        <source>保留已经存在的元器件数据，并追加新的元器件</source>
        <translation type="vanished">Preserve existing component data and append new components</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="692"/>
        <source>更新</source>
        <translation>Update</translation>
    </message>
    <message>
        <source>覆盖已经存在的元器件数据，并追加新的元器件</source>
        <translation type="vanished">Overwrite existing component data and append new components</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportProgressCard.qml" line="11"/>
        <source>转换进度</source>
        <translation>Export Progress</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportResultsCard.qml" line="15"/>
        <source>转换结果</source>
        <translation>Export Results</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportButtonsSection.qml" line="83"/>
        <source>重试失败项</source>
        <translation>Retry Failed Items</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="22"/>
        <source>导出统计</source>
        <translation>Export Statistics</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="29"/>
        <source>基本统计</source>
        <translation>Basic Statistics</translation>
    </message>
    <message>
        <source>时间统计</source>
        <translation type="vanished">Time Statistics</translation>
    </message>
    <message>
        <source>网络统计</source>
        <translation type="vanished">Network Statistics</translation>
    </message>
    <message>
        <source>峰值内存</source>
        <translation type="vanished">Peak Memory</translation>
    </message>
    <message>
        <source>打开详细统计报告</source>
        <translation type="vanished">Open Detailed Report</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="162"/>
        <source>打开缓存目录</source>
        <translation>Open Cache Directory</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportButtonsSection.qml" line="51"/>
        <location filename="../../src/ui/qml/components/SidebarExportControls.qml" line="90"/>
        <source>打开导出目录</source>
        <translation>Open Export Directory</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportButtonsSection.qml" line="23"/>
        <source>错误</source>
        <translation>Error</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportButtonsSection.qml" line="26"/>
        <source>打开导出目录失败，请检查导出路径是否存在。</source>
        <translation>Failed to open export directory. Please check if the export path exists.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/BomImportCard.qml" line="31"/>
        <source>未选择文件</source>
        <translation>No File Selected</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="108"/>
        <location filename="../../src/ui/qml/components/KiCadSettingsCard.qml" line="44"/>
        <source>3D模型</source>
        <translation>3D</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="453"/>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="117"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="483"/>
        <source>预览图</source>
        <translation>Preview</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="122"/>
        <source>手册</source>
        <translation>Datasheet</translation>
    </message>
    <message>
        <source>保留已存在的元器件</source>
        <translation type="vanished">Keep Existing Components</translation>
    </message>
    <message>
        <source>覆盖已存在的元器件</source>
        <translation type="vanished">Overwrite Existing Components</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/MainWindow.qml" line="207"/>
        <source>选择缓存目录</source>
        <translation>Select Cache Directory</translation>
    </message>
    <message>
        <source>缓存目录无法使用</source>
        <translation>Cache Directory Unavailable</translation>
    </message>
    <message>
        <source>所选目录未切换，当前缓存目录保持不变。</source>
        <translation>The selected directory was not applied. The current cache directory remains active.</translation>
    </message>
    <message>
        <source>选择路径</source>
        <translation>Selected Path</translation>
    </message>
    <message>
        <source>拒绝原因</source>
        <translation>Reason</translation>
    </message>
    <message>
        <source>可选目录条件</source>
        <translation>Allowed Directory Conditions</translation>
    </message>
    <message>
        <source>空目录（应用会创建并写入所有权标记）；已包含 EasyKiConverter 所有权标记的目录；或可安全接管的旧缓存目录。主目录本身、文件系统根目录、包含符号链接的路径，以及非空且无法证明归属的目录不会被接受。</source>
        <translation>An empty directory (the app creates it and writes an ownership marker), a directory with a valid EasyKiConverter ownership marker, or a recognizable legacy cache directory that can be safely adopted. The home directory itself, filesystem roots, paths containing symbolic links, and non-empty directories without verifiable ownership are not accepted.</translation>
    </message>
    <message>
        <source>重新选择</source>
        <translation>Choose Again</translation>
    </message>
    <message>
        <source>关闭</source>
        <translation>Close</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportProgressCard.qml" line="26"/>
        <source>数据抓取</source>
        <translation>Data Fetch</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportProgressCard.qml" line="49"/>
        <source>数据处理</source>
        <translation>Data Processing</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportProgressCard.qml" line="72"/>
        <source>文件写入</source>
        <translation>File Writing</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="13"/>
        <source>确认清空缓存</source>
        <translation>Confirm Clear Cache</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="14"/>
        <source>移入回收站</source>
        <translation>Move to Trash</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="15"/>
        <source>取消</source>
        <translation>Cancel</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="16"/>
        <source>将处理 %1 个已验证的 EasyKiConverter 缓存条目，并移入系统回收站。未知文件、目录和无法验证的内容会保留；如果回收站不可用，原数据不会被删除。是否继续？</source>
        <translation>Move %1 verified EasyKiConverter cache entries to the system trash. Unknown files, directories, and unverifiable content will be preserved; if the trash is unavailable, the original data will not be deleted. Continue?</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="38"/>
        <source>总数</source>
        <translation>Total</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="43"/>
        <source>成功</source>
        <translation>Success</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="49"/>
        <source>失败</source>
        <translation>Failed</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="55"/>
        <source>成功率</source>
        <translation>Success Rate</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="71"/>
        <source>抓取进度</source>
        <translation>Fetch Progress</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="76"/>
        <source>处理进度</source>
        <translation>Processing Progress</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="81"/>
        <source>写入进度</source>
        <translation>Write Progress</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="88"/>
        <source>导出详情</source>
        <translation>Export Details</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="137"/>
        <source>打开输出目录</source>
        <translation>Open Output Directory</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="151"/>
        <source>清空缓存</source>
        <translation>Clear Cache</translation>
    </message>
    <message>
        <source>总耗时</source>
        <translation type="vanished">Total Time</translation>
    </message>
    <message>
        <source>平均抓取</source>
        <translation type="vanished">Avg Fetch</translation>
    </message>
    <message>
        <source>平均处理</source>
        <translation type="vanished">Avg Process</translation>
    </message>
    <message>
        <source>平均写入</source>
        <translation type="vanished">Avg Write</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="98"/>
        <source>符号</source>
        <translation>Symbols</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportStatisticsCard.qml" line="103"/>
        <source>封装</source>
        <translation>Footprints</translation>
    </message>
    <message>
        <source>总请求数</source>
        <translation type="vanished">Total Requests</translation>
    </message>
    <message>
        <source>重试次数</source>
        <translation type="vanished">Retries</translation>
    </message>
    <message>
        <source>平均延迟</source>
        <translation type="vanished">Avg Latency</translation>
    </message>
    <message>
        <source>速率限制</source>
        <translation type="vanished">Rate Limit</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportButtonsSection.qml" line="81"/>
        <location filename="../../src/ui/qml/MainWindow.qml" line="795"/>
        <source>正在转换...</source>
        <translation>Exporting...</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportButtonsSection.qml" line="84"/>
        <source>开始转换</source>
        <translation>Start Export</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportButtonsSection.qml" line="148"/>
        <source>正在停止...</source>
        <translation>Stopping...</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportButtonsSection.qml" line="148"/>
        <source>停止转换</source>
        <translation>Stop Export</translation>
    </message>
    <message>
        <source>导出符号库文件</source>
        <translation type="vanished">Export symbol library files</translation>
    </message>
    <message>
        <source>导出封装库文件</source>
        <translation type="vanished">Export footprint library files</translation>
    </message>
    <message>
        <source>导出 3D 模型文件</source>
        <translation type="vanished">Export 3D model files</translation>
    </message>
    <message>
        <source>导出预览图文件</source>
        <translation type="vanished">Export preview image files</translation>
    </message>
    <message>
        <source>导出数据手册文件</source>
        <translation type="vanished">Export datasheet files</translation>
    </message>
    <message>
        <source>相对(推荐)</source>
        <translation type="vanished">Relative (Recommended)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/KiCadSettingsCard.qml" line="166"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="446"/>
        <source>绝对</source>
        <translation>Absolute</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateBanner.qml" line="52"/>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="91"/>
        <source>发现新版本 %1</source>
        <translation>New version %1 found</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateBanner.qml" line="52"/>
        <source>更新检查失败</source>
        <translation>Update check failed</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateBanner.qml" line="59"/>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="109"/>
        <source>当前版本 %1，最新发布：%2</source>
        <translation>Current version %1, latest release: %2</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateBanner.qml" line="59"/>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="110"/>
        <source>当前版本 %1，可前往 GitHub 查看发布说明。</source>
        <translation>Current version %1, please visit GitHub to view release notes.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateBanner.qml" line="59"/>
        <source>正在从 GitHub 获取最新发布信息...</source>
        <translation>Fetching the latest release information from GitHub...</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateBanner.qml" line="59"/>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="85"/>
        <source>更新检查失败，可稍后重试。</source>
        <translation>Update check failed. Please try again later.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="107"/>
        <source>GitHub 暂时限制了更新检查，请稍后重试。</source>
        <translation>GitHub temporarily limited update checks. Please try again later.</translation>
    </message>
    <message>
        <source>更新中心</source>
        <translation>Update center</translation>
    </message>
    <message>
        <source>估算中</source>
        <translation>Estimating…</translation>
    </message>
    <message>
        <source>更新成功，当前版本 %1。</source>
        <translation>Update successful. You are running %1.</translation>
    </message>
    <message>
        <source>安装已取消，保留已下载的文件。</source>
        <translation>Installation cancelled. Your downloaded files have been kept.</translation>
    </message>
    <message>
        <source>新版本启动失败，已恢复原版本。</source>
        <translation>The new version could not start. The previous version has been restored.</translation>
    </message>
    <message>
        <source>正在确认更新结果。</source>
        <translation>Checking the update result.</translation>
    </message>
    <message>
        <source>升级未完成。请查看日志，备份配置后从发布页下载修复。</source>
        <translation>Update incomplete. Check the log, back up your settings and download the installer from the release page to repair the app.</translation>
    </message>
    <message>
        <source>请等待验证或导出结束，并关闭其他运行实例。</source>
        <translation>Wait for validation or export to finish and close other running instances.</translation>
    </message>
    <message>
        <source>安装助手响应超时，应用仍在运行。</source>
        <translation>The installer helper timed out. The app is still running.</translation>
    </message>
    <message>
        <source>签名或发布者验证失败，已阻止安装。</source>
        <translation>Installation blocked because the signature or publisher could not be verified.</translation>
    </message>
    <message>
        <source>未获得安装权限，请检查系统授权。</source>
        <translation>Installation permission was denied. Check your system permissions.</translation>
    </message>
    <message>
        <source>此分发类型暂不支持应用内安装。</source>
        <translation>In-app installation is unavailable for this distribution.</translation>
    </message>
    <message>
        <source>安装包已失效，请刷新后重新下载。</source>
        <translation>The package is missing or invalid. Refresh and download it again.</translation>
    </message>
    <message>
        <source>正在交接…</source>
        <translation>Preparing…</translation>
    </message>
    <message>
        <source>取消安装</source>
        <translation>Cancel installation</translation>
    </message>
    <message>
        <source>在后台继续</source>
        <translation>Continue in background</translation>
    </message>
    <message>
        <source>安装版</source>
        <translation>Installer</translation>
    </message>
    <message>
        <source>便携版</source>
        <translation>Portable</translation>
    </message>
    <message>
        <source>分发类型未知</source>
        <translation>Unknown distribution</translation>
    </message>
    <message>
        <source>知道了</source>
        <translation>Dismiss</translation>
    </message>
    <message>
        <source>查看升级日志</source>
        <translation>View update log</translation>
    </message>
    <message>
        <source>更新通道</source>
        <translation>Update channel</translation>
    </message>
    <message>
        <source>正式版 · Stable</source>
        <translation>Stable</translation>
    </message>
    <message>
        <source>测试版 · Beta</source>
        <translation>Beta</translation>
    </message>
    <message>
        <source>夜间版 · Nightly</source>
        <translation>Nightly</translation>
    </message>
    <message>
        <source>打开系统更新</source>
        <translation>Open system updates</translation>
    </message>
    <message>
        <source>目标版本</source>
        <translation>Target version</translation>
    </message>
    <message>
        <source>暂无版本，刷新</source>
        <translation>No releases. Refresh</translation>
    </message>
    <message>
        <source>最近版本</source>
        <translation>Recent versions</translation>
    </message>
    <message>
        <source>将在退出时安装 %1。</source>
        <translation>Version %1 will be installed when you exit.</translation>
    </message>
    <message>
        <source>将在任务完成后安装 %1。</source>
        <translation>Version %1 will be installed when tasks finish.</translation>
    </message>
    <message>
        <source>正在准备安装 %1，请等待系统授权。</source>
        <translation>Preparing to install %1. Wait for system authorization.</translation>
    </message>
    <message>
        <source>正在校验文件大小和 SHA-256…</source>
        <translation>Verifying file size and SHA-256…</translation>
    </message>
    <message>
        <source>下载已暂停。</source>
        <translation>Download paused.</translation>
    </message>
    <message>
        <source>将重装当前版本。</source>
        <translation>This will reinstall the current version.</translation>
    </message>
    <message>
        <source>将切换更新通道，请确认兼容性。</source>
        <translation>This will switch update channels. Check compatibility before proceeding.</translation>
    </message>
    <message>
        <source>将立即安装 %1。</source>
        <translation>Version %1 will be installed now.</translation>
    </message>
    <message>
        <source>安装后将重启应用，请先保存工作并核对系统授权提示。</source>
        <translation>The app will restart after installation. Save your work first and check the system permission prompt.</translation>
    </message>
    <message>
        <source>文件大小和 SHA-256 校验通过。</source>
        <translation>File size and SHA-256 verified.</translation>
    </message>
    <message>
        <source>缺少可信签名或验证未通过，无法自动安装。请从发布页手动下载并核对发布者。</source>
        <translation>A trusted signature is missing or verification failed. Download manually from the release page and verify the publisher.</translation>
    </message>
    <message>
        <source>无法识别安装类型，请在发布页选择适用的软件包。</source>
        <translation>Unknown installation type. Choose a compatible package on the release page.</translation>
    </message>
    <message>
        <source>请通过系统管理的更新入口安装。</source>
        <translation>Use the system update service to install this version.</translation>
    </message>
    <message>
        <source>选择下载后可关闭窗口，任务将在后台继续。</source>
        <translation>After starting a download, you can close this dialog. The download will continue in the background.</translation>
    </message>
    <message>
        <source>剩余 %1</source>
        <translation>%1 remaining</translation>
    </message>
    <message>
        <source>继续下载</source>
        <translation>Resume download</translation>
    </message>
    <message>
        <source>暂停下载</source>
        <translation>Pause download</translation>
    </message>
    <message>
        <source>正在校验…</source>
        <translation>Verifying…</translation>
    </message>
    <message>
        <source>重新下载</source>
        <translation>Download again</translation>
    </message>
    <message>
        <source>取消预约</source>
        <translation>Cancel schedule</translation>
    </message>
    <message>
        <source>确认预约</source>
        <translation>Confirm schedule</translation>
    </message>
    <message>
        <source>稍后安装</source>
        <translation>Install later</translation>
    </message>
    <message>
        <source>任务完成后安装</source>
        <translation>Install when tasks finish</translation>
    </message>
    <message>
        <source>退出时安装</source>
        <translation>Install on exit</translation>
    </message>
    <message>
        <source>自动安装不可用，请在安装前独立核对发布者。</source>
        <translation>Automatic installation is unavailable. Verify the publisher independently before installing.</translation>
    </message>
    <message>
        <source>收起更新说明</source>
        <translation>Hide release notes</translation>
    </message>
    <message>
        <source>查看更新说明</source>
        <translation>Show release notes</translation>
    </message>
    <message>
        <source>自动下载更新</source>
        <translation>Download automatically</translation>
    </message>
    <message>
        <source>退出时自动安装</source>
        <translation>Install on exit</translation>
    </message>
    <message>
        <source>仅校验文件大小和 SHA-256，未验证发布者。下载后请手动核对，不会自动安装。</source>
        <translation>Only size and SHA-256 are checked. Verify the publisher yourself after downloading. Automatic installation is disabled.</translation>
    </message>
    <message>
        <source>当前通道未配置可信签名，仅支持手动下载。</source>
        <translation>No trusted signing key is configured for this channel. Only manual downloads are available.</translation>
    </message>
    <message>
        <source>升级未完成，需要修复。</source>
        <translation>Update incomplete. Repair required.</translation>
    </message>
    <message>
        <source>已预约安装 %1</source>
        <translation>Scheduled installation of %1</translation>
    </message>
    <message>
        <source>正在准备安装 %1</source>
        <translation>Preparing to install %1</translation>
    </message>
    <message>
        <source>安装未完成</source>
        <translation>Installation incomplete</translation>
    </message>
    <message>
        <source>正在下载 %1</source>
        <translation>Downloading %1</translation>
    </message>
    <message>
        <source>已下载 %1</source>
        <translation>Downloaded %1</translation>
    </message>
    <message>
        <source>下载未完成</source>
        <translation>Download incomplete</translation>
    </message>
    <message>
        <source>请在更新中心查看详情。</source>
        <translation>See the update center for details.</translation>
    </message>
    <message>
        <source>正在加载版本…</source>
        <translation>Loading versions…</translation>
    </message>
    <message>
        <source>重新加载版本列表</source>
        <translation>Reload version list</translation>
    </message>
    <message>
        <source>暂无正式版，刷新</source>
        <translation>No stable releases. Refresh</translation>
    </message>
    <message>
        <source>刷新</source>
        <translation>Refresh</translation>
    </message>
    <message>
        <source>最近的正式版本</source>
        <translation>Recent stable versions</translation>
    </message>
    <message>
        <source>发布页</source>
        <translation>Release page</translation>
    </message>
    <message>
        <source>回退到旧版前请备份配置。旧版可能无法读取新版数据。</source>
        <translation>Back up your settings before downgrading. Older versions may not read newer data.</translation>
    </message>
    <message>
        <source>当前版本，可下载后手动重装。</source>
        <translation>Current version. Download to reinstall manually.</translation>
    </message>
    <message>
        <source>浏览器下载</source>
        <translation>Download in browser</translation>
    </message>
    <message>
        <source>下载旧版</source>
        <translation>Download older version</translation>
    </message>
    <message>
        <source>下载重装包</source>
        <translation>Download for reinstall</translation>
    </message>
    <message>
        <source>GitHub 接口限流，请从发布页下载或稍后刷新。</source>
        <translation>GitHub rate limit reached. Download from the release page or refresh later.</translation>
    </message>
    <message>
        <source>无法识别安装类型，请在发布页选择安装版或便携版。</source>
        <translation>Unknown installation type. Choose the installer or portable package on the release page.</translation>
    </message>
    <message>
        <source>未匹配到适用的安装包，请查看发布页。</source>
        <translation>No matching package found. Check the release page.</translation>
    </message>
    <message>
        <source>无法在应用内校验此包，浏览器下载后请核对文件。</source>
        <translation>This app cannot verify the package. Verify the file after downloading it in your browser.</translation>
    </message>
    <message>
        <source>请在发布页下载适用于当前系统的软件包。</source>
        <translation>Download the package for your system from the release page.</translation>
    </message>
    <message>
        <source>确认退出并安装</source>
        <translation>Confirm exit and install</translation>
    </message>
    <message>
        <source>安装并重启</source>
        <translation>Install and restart</translation>
    </message>
    <message>
        <source>请等待验证或导出任务结束后再安装。</source>
        <translation>Wait for validation or export to finish before installing.</translation>
    </message>
    <message>
        <source>无法启动安装，请重新下载或打开文件夹手动安装。</source>
        <translation>Cannot start setup. Download again or open the folder to install manually.</translation>
    </message>
    <message>
        <source>将退出并安装 %1，成功后自动重启应用。请保存工作、备份配置并核对系统授权提示中的发布者。</source>
        <translation>The app will exit, install %1 and restart on success. Save your work, back up settings and check the publisher in the Windows prompt.</translation>
    </message>
    <message>
        <source>可下载后手动升级。</source>
        <translation>Download to upgrade manually.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateBanner.qml" line="72"/>
        <source>下载更新包</source>
        <translation>Download Update</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateBanner.qml" line="72"/>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="32"/>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="48"/>
        <source>打开 Release 页面</source>
        <translation>Open Release Page</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateBanner.qml" line="87"/>
        <source>稍后提醒</source>
        <translation>Remind Later</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateBanner.qml" line="111"/>
        <source>忽略此版本</source>
        <translation>Ignore This Version</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/MainWindow.qml" line="388"/>
        <source>元器件添加方式</source>
        <translation>Component Input Method</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/MainWindow.qml" line="420"/>
        <source>手动添加元器件</source>
        <translation>Add Component Manually</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/MainWindow.qml" line="420"/>
        <source>通过BOM表导入元器件</source>
        <translation>Import Components from BOM</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/MainWindow.qml" line="630"/>
        <source>点击选择 BOM 文件</source>
        <translation>Click to Select BOM File</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/MainWindow.qml" line="645"/>
        <source>文件已就绪</source>
        <translation>File Ready</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/MainWindow.qml" line="646"/>
        <source>支持格式: .xlsx, .csv, .txt</source>
        <translation>Supported formats: .xlsx, .csv, .txt</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/MainWindow.qml" line="796"/>
        <source>转换完成</source>
        <translation>Conversion Complete</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="109"/>
        <source>输出配置</source>
        <translation>Output Configuration</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/TitleBar.qml" line="79"/>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="13"/>
        <source>版本更新</source>
        <translation>Updates</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="14"/>
        <source>当前版本 %1</source>
        <translation>Current version %1</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateBanner.qml" line="52"/>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="83"/>
        <source>正在检查更新</source>
        <translation>Checking for updates</translation>
    </message>
    <message>
        <source>检查失败：%1</source>
        <translation type="vanished">Check failed: %1</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="87"/>
        <source>已是最新版本</source>
        <translation>Already up to date</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="89"/>
        <source>已忽略当前版本</source>
        <translation>Current version ignored</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="92"/>
        <source>尚未检查</source>
        <translation>Not checked yet</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="19"/>
        <source>检查更新</source>
        <translation>Check for Updates</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="107"/>
        <source>更新检查失败，请稍后重试。</source>
        <translation>Update check failed. Please try again later.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="120"/>
        <source>启动时自动检查</source>
        <translation>Check Automatically at Startup</translation>
    </message>
    <message>
        <source>Xpedition 当前不支持 3D 模型关联</source>
        <translation type="vanished">Xpedition does not support native 3D associations; standalone model files are available</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="414"/>
        <source>路径</source>
        <translation>Path</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="113"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="135"/>
        <source>选择目录...</source>
        <translation>Select Directory...</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/KiCadSettingsCard.qml" line="21"/>
        <source>导出 .kicad_sym 符号库文件</source>
        <translation>Export a .kicad_sym symbol library</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/KiCadSettingsCard.qml" line="32"/>
        <source>导出 .kicad_mod 封装库文件</source>
        <translation>Export a .kicad_mod footprint library</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/KiCadSettingsCard.qml" line="45"/>
        <source>导出 WRL/STEP 3D 模型文件</source>
        <translation>Export WRL/STEP 3D model files</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/KiCadSettingsCard.qml" line="186"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="745"/>
        <source>符号库描述</source>
        <translation>Symbol Library Description</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/KiCadSettingsCard.qml" line="219"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="754"/>
        <source>封装库描述</source>
        <translation>Footprint Library Description</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="742"/>
        <source>库信息 (可选)</source>
        <translation>Library Info (Optional)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="147"/>
        <source>导出内容</source>
        <translation>Export Content</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="184"/>
        <source>3D 模型</source>
        <translation>3D Model</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="463"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="492"/>
        <source>数据手册</source>
        <translation>Datasheet</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="310"/>
        <source>格式</source>
        <translation>Format</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/KiCadSettingsCard.qml" line="143"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="446"/>
        <source>相对</source>
        <translation>Relative</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="692"/>
        <source>覆盖</source>
        <translation>Overwrite</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="723"/>
        <source>保留已有元器件，追加新的</source>
        <translation>Keep existing components, append new ones</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="723"/>
        <source>覆盖已有元器件，追加新的</source>
        <translation>Overwrite existing components, append new ones</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="653"/>
        <source>运行策略</source>
        <translation>Runtime Strategy</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="606"/>
        <source>Xpedition 导出说明：
- 符号库导出为 _Symbols.zip
- 封装库导出为 _Footprints.zip
- 三维模型由独立阶段输出为 WRL/STEP 文件，不写入原生关联
- 当前仅支持覆盖导出，不支持追加、更新或重试
- 当前支持基础引脚、矩形、折线、圆形和圆弧图元</source>
        <translation>Xpedition export:
- Symbols are written to _Symbols.zip
- Footprints are written to _Footprints.zip
- 3D models are emitted as standalone WRL/STEP files without native associations
- Only replacement export is supported; append, update, and retry are rejected
- Basic pins, rectangles, polylines, circles, and arcs are supported</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="731"/>
        <source>弱网模式</source>
        <translation>Weak Network Mode</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarPanel.qml" line="110"/>
        <source>展开设置</source>
        <translation>Expand Settings</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarPanel.qml" line="174"/>
        <source>收起设置</source>
        <translation>Collapse Settings</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarExportControls.qml" line="63"/>
        <source>请先添加元器件</source>
        <translation>Please add components first</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarExportControls.qml" line="67"/>
        <source>请至少选择一种导出类型</source>
        <translation>Please select at least one export type</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarExportControls.qml" line="33"/>
        <source>开始导出</source>
        <translation>Start Export</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarExportControls.qml" line="61"/>
        <source>正在导出中...</source>
        <translation>Exporting...</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarExportControls.qml" line="30"/>
        <source>导出中</source>
        <translation>Exporting</translation>
    </message>
    <message>
        <source>转换中</source>
        <translation type="vanished">Converting</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/MainWindow.qml" line="844"/>
        <source>停止</source>
        <translation>Stop</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/MainWindow.qml" line="844"/>
        <source>停止中</source>
        <translation>Stopping</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/UpdateBanner.qml" line="72"/>
        <location filename="../../src/ui/qml/components/UpdateDialog.qml" line="19"/>
        <source>重试</source>
        <translation>Retry</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarExportControls.qml" line="32"/>
        <source>重试失败</source>
        <translation>Retry Failed</translation>
    </message>
    <message>
        <source>就绪</source>
        <translation type="vanished">Ready</translation>
    </message>
    <message>
        <source>有 %1 项失败</source>
        <translation type="vanished">%1 item(s) failed</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/MainWindow.qml" line="827"/>
        <source>打开目录</source>
        <translation>Open Directory</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AltiumSettingsCard.qml" line="19"/>
        <source>符号库 (.SchLib)</source>
        <translation>Symbol Library (.SchLib)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AltiumSettingsCard.qml" line="20"/>
        <source>导出 Altium .SchLib 符号库文件</source>
        <translation>Export an Altium .SchLib symbol library</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AltiumSettingsCard.qml" line="29"/>
        <source>封装库 (.PcbLib)</source>
        <translation>Footprint Library (.PcbLib)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AltiumSettingsCard.qml" line="30"/>
        <source>导出 Altium .PcbLib 封装库文件</source>
        <translation>Export an Altium .PcbLib footprint library</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AllegroSettingsCard.qml" line="37"/>
        <location filename="../../src/ui/qml/components/AltiumSettingsCard.qml" line="39"/>
        <source>3D模型 (STEP)</source>
        <translation>3D Model (STEP)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AltiumSettingsCard.qml" line="40"/>
        <source>导出 STEP 格式 3D 模型</source>
        <translation>Export STEP 3D models</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AltiumSettingsCard.qml" line="64"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="549"/>
        <source>Altium 导出说明：
- 符号库导出为 .SchLib 格式
- 封装库导出为 .PcbLib 格式
- 3D 模型以 STEP 格式嵌入封装
- 生成的文件可直接在 Altium Designer 中打开</source>
        <translation>Altium export notes:
- Symbols are exported as .SchLib files
- Footprints are exported as .PcbLib files
- STEP 3D models are embedded in footprints
- Generated files can be opened directly in Altium Designer</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/PadsSettingsCard.qml" line="15"/>
        <source>PADS PCB Decal 封装</source>
        <translation>PADS PCB Decal Footprint</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/PadsSettingsCard.qml" line="16"/>
        <source>生成 PADS Parts Library ASCII .d 封装文件</source>
        <translation>Generate a PADS Parts Library ASCII .d footprint file</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/PadsSettingsCard.qml" line="36"/>
        <source>PADS 导出说明：
- 符号输出为 ASCII Schematic Decal（.c）和 Part Type（.p）
- 封装输出为 ASCII PCB Decal（.d）
- 3D 模型由独立阶段输出，不写入原生关联
- 不支持更新、追加和重试模式
- 无法无损表达的图元会在导出诊断中报告错误</source>
        <translation>PADS export notes:
- Symbols are written as ASCII Schematic Decals (.c) and Part Types (.p)
- Footprints are written as ASCII PCB Decals (.d)
- 3D models are emitted by the independent stage without native associations
- Update, append, and retry modes are not supported
- Geometry that cannot be represented losslessly is reported in export diagnostics</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AllegroSettingsCard.qml" line="19"/>
        <source>符号 Import Package</source>
        <translation>Symbol Import Package</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AllegroSettingsCard.qml" line="20"/>
        <source>将符号和引脚语义写入 Allegro Import Package</source>
        <translation>Write symbol and pin semantics to the Allegro Import Package</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AllegroSettingsCard.qml" line="28"/>
        <source>封装 Import Package</source>
        <translation>Footprint Import Package</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AllegroSettingsCard.qml" line="29"/>
        <source>生成 Allegro 封装导入包，不直接生成 .dra/.psm/.pad</source>
        <translation>Generate an Allegro footprint package without writing .dra/.psm/.pad directly</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AllegroSettingsCard.qml" line="38"/>
        <source>将 STEP 数据和坐标变换写入 Allegro Import Package</source>
        <translation>Write STEP data and coordinate transforms to the Allegro Import Package</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/AllegroSettingsCard.qml" line="61"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="642"/>
        <source>Allegro 导出说明：
- Import Package 包含规范化 Symbol、Footprint、Pin-Pad 关联和 STEP 数据
- 不生成原生 Allegro Symbol、OLB、.dra/.psm/.pad
- 需要在 Cadence Allegro 环境中继续生成目标库
- 不支持更新和重试模式
- Place Bound 缺失时会在诊断中说明回退策略</source>
        <translation>Allegro export notes:
- The Import Package contains normalized Symbol, Footprint, Pin-Pad mapping and STEP data
- It does not generate native Allegro Symbol, OLB, .dra/.psm/.pad files
- Continue library generation in a Cadence Allegro environment
- Update and retry modes are not supported
- Place Bound fallback is reported in diagnostics</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="42"/>
        <source>LibrePCB：选择项目根目录或项目的 library 目录可自动安装到项目和 Workspace 本地库；选择普通目录时，将生成 .lplib 目录，需手动复制到 Workspace/data/libraries/local/。</source>
        <translation>LibrePCB: selecting a project root or its library directory installs the library into the project and the local Workspace library; selecting an ordinary directory creates a .lplib directory that must be copied to Workspace/data/libraries/local/.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="97"/>
        <source>LibrePCB：项目根目录或 project/library 可自动安装；普通目录需将生成的 .lplib 复制到 Workspace/data/libraries/local/。</source>
        <translation>LibrePCB: a project root or project/library installs automatically; an ordinary directory requires copying the generated .lplib directory to Workspace/data/libraries/local/.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="369"/>
        <source>追加模式（不支持）</source>
        <translation>Append (N/A)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="436"/>
        <source>完整覆盖</source>
        <translation>Replace</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="485"/>
        <source>当前目标仅支持覆盖模式；追加和更新不可用</source>
        <translation>The selected target supports full replacement only; append and update are unavailable</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportButtonsSection.qml" line="83"/>
        <source>不支持重试，请重新导出</source>
        <translation>Retry is not supported. Please export again.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="445"/>
        <source>覆盖模式</source>
        <translation>Replace</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="697"/>
        <source>覆盖：重新生成完整库并替换已有输出，请确认旧库可以被替换</source>
        <translation>Rebuild the library and replace the existing output.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="654"/>
        <source>追加（不支持）</source>
        <translation>Append (N/A)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="654"/>
        <source>更新（不支持）</source>
        <translation>Update (N/A)</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="487"/>
        <source>追加：保留已有库内容，只加入新的元器件；已有同名内容不会被覆盖</source>
        <translation>Keep existing items; add new ones. Same-name items stay unchanged.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="695"/>
        <source>更新：在已有库基础上处理缺失或变化内容，并保留未参与本次导出的内容</source>
        <translation>Update missing or changed items; keep other existing content.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ExportSettingsBaseCard.qml" line="490"/>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="697"/>
        <source>覆盖：重新生成完整库并替换已有输出，请确认输出路径中的旧库可以被替换</source>
        <translation>Rebuild the library and replace the existing output.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="692"/>
        <source>覆盖：重新生成完整库；当前目标不支持追加、更新或失败重试</source>
        <translation>Only replacement is available; append, update, and retry are disabled.</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SidebarSettingsView.qml" line="604"/>
        <source>LibrePCB 导出说明：
- 原生库只支持完整覆盖导出
- 不支持追加、更新或失败重试
- 符号必须是单部件，缺失或重复引脚编号会拒绝导出
- 不可表达的焊盘和图元会产生诊断或拒绝导出
- 三维模型使用 IR 中的 STEP 数据，WRL 选项不可用</source>
        <translation>LibrePCB export notes:
- Native libraries support full replacement export only
- Append, update, and retry are not supported
- Symbols must have a single part; missing or duplicate pin numbers are rejected
- Unrepresentable pads and graphics produce diagnostics or reject the export
- 3D models use STEP data from the IR; the WRL option is unavailable</translation>
    </message>
    <message>
        <source>输入格式</source>
        <translation>Input format</translation>
    </message>
    <message>
        <source>符号库导入</source>
        <translation>Symbol library import</translation>
    </message>
    <message>
        <source>导入库文件</source>
        <translation>Import library files</translation>
    </message>
    <message>
        <source>导入结果（%1 个符号，已选 %2）</source>
        <translation>Import results (%1 symbols, %2 selected)</translation>
    </message>
    <message>
        <source>文件与诊断</source>
        <translation>Files and diagnostics</translation>
    </message>
    <message>
        <source>：成功导入 %1 个符号</source>
        <translation>: imported %1 symbols</translation>
    </message>
    <message>
        <source>：导入失败</source>
        <translation>: import failed</translation>
    </message>
    <message>
        <source>错误 %1 · 警告 %2</source>
        <translation>Errors %1 · Warnings %2</translation>
    </message>
    <message>
        <source>[错误] </source>
        <translation>[Error] </translation>
    </message>
    <message>
        <source>[警告] </source>
        <translation>[Warning] </translation>
    </message>
    <message>
        <source>[提示] </source>
        <translation>[Info] </translation>
    </message>
    <message>
        <source>全选</source>
        <translation>Select all</translation>
    </message>
    <message>
        <source>导出所选符号</source>
        <translation>Export selected symbols</translation>
    </message>
    <message>
        <source>选择符号库文件</source>
        <translation>Select symbol library files</translation>
    </message>
    <message>
        <source>所有文件 (*.*)</source>
        <translation>All files (*.*)</translation>
    </message>
</context>
<context>
    <name>QObject</name>
    <message>
        <source>导出完成</source>
        <translation type="vanished">Export Complete</translation>
    </message>
    <message>
        <source>导出失败：%1 个元器件全部失败</source>
        <translation type="vanished">Export failed: All %1 components failed</translation>
    </message>
    <message>
        <source>成功 %1 个，失败 %2 个</source>
        <translation type="vanished">Success: %1, Failed: %2</translation>
    </message>
    <message>
        <source>
输出：符号 %1 · 封装 %2 · 3D %3</source>
        <translation type="vanished">
Output: Symbols %1 · Footprints %2 · 3D %3</translation>
    </message>
    <message>
        <source>成功导出 1 个元器件</source>
        <translation type="vanished">Successfully exported 1 component</translation>
    </message>
    <message>
        <source>成功导出 %1 个元器件</source>
        <translation type="vanished">Successfully exported %1 components</translation>
    </message>
    <message>
        <source>输出：符号 %1 · 封装 %2 · 3D %3</source>
        <translation type="vanished">Output: Symbols %1 · Footprints %2 · 3D %3</translation>
    </message>
    <message>
        <source>%1 秒</source>
        <translation type="vanished">%1 seconds</translation>
    </message>
    <message>
        <source>%1 分 %2 秒</source>
        <translation type="vanished">%1 min %2 sec</translation>
    </message>
    <message>
        <source>耗时：%1</source>
        <translation type="vanished">Time: %1</translation>
    </message>
    <message>
        <source>EasyKiConverter - LCSC 转换工具</source>
        <translation type="vanished">EasyKiConverter - LCSC Conversion Tool</translation>
    </message>
    <message>
        <source>显示窗口</source>
        <translation type="vanished">Show Window</translation>
    </message>
    <message>
        <source>退出</source>
        <translation type="vanished">Exit</translation>
    </message>
</context>
<context>
    <name>ResultListItem</name>
    <message><source>无 3D 模型</source><translation>No 3D model</translation></message>
    <message>
        <source>已解析，等待写入库文件</source>
        <translation>Parsed, waiting for library write</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="196"/>
        <source>符号: %1</source>
        <translation>Symbol: %1</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="217"/>
        <source>封装: %1</source>
        <translation>Footprint: %1</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="44"/>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="54"/>
        <source>已导出</source>
        <translation>Exported</translation>
    </message>
    <message>
        <source>已复制 ID</source>
        <translation type="obsolete">ID Copied</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="119"/>
        <source>已复制</source>
        <translation>Copied</translation>
    </message>
    <message>
        <source>未完成</source>
        <translation type="vanished">Pending</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="46"/>
        <source>失败</source>
        <translation>Failed</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="48"/>
        <source>处理中</source>
        <translation>Processing</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="50"/>
        <source>已跳过</source>
        <translation>Skipped</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="52"/>
        <source>未启用</source>
        <translation>Not Enabled</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="55"/>
        <source>等待中</source>
        <translation>Waiting</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="238"/>
        <source>3D模型: %1</source>
        <translation>3D Model: %1</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="259"/>
        <source>预览图: %1</source>
        <translation>Preview: %1</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="280"/>
        <source>手册: %1</source>
        <translation>Datasheet: %1</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="319"/>
        <source>重试</source>
        <translation>Retry</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/ResultListItem.qml" line="354"/>
        <source>删除</source>
        <translation>Delete</translation>
    </message>
    <message>
        <source>使用缓存导出</source>
        <translation>Exported from cache</translation>
    </message>
    <message>
        <source>已保留已有文件</source>
        <translation>Existing file retained</translation>
    </message>
</context>
<context>
    <name>SliderDialogBase</name>
    <message>
        <location filename="../../src/ui/qml/components/SliderDialogBase.qml" line="50"/>
        <source>对话框</source>
        <translation>Dialog</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/SliderDialogBase.qml" line="51"/>
        <source>提示信息</source>
        <translation>Prompt</translation>
    </message>
</context>
<context>
    <name>SystemTrayManager</name>
    <message>
        <source>EasyKiConverter - LCSC 转换工具</source>
        <translation type="vanished">EasyKiConverter - LCSC Converter</translation>
    </message>
    <message>
        <source>显示窗口</source>
        <translation type="vanished">Show Window</translation>
    </message>
    <message>
        <source>退出</source>
        <translation type="vanished">Quit</translation>
    </message>
    <message>
        <source>导出完成</source>
        <translation type="vanished">Export Complete</translation>
    </message>
    <message>
        <source>导出失败：%1 个元器件全部失败</source>
        <translation type="vanished">Export failed: all %1 components failed</translation>
    </message>
    <message>
        <source>成功 %1 个，失败 %2 个</source>
        <translation type="vanished">%1 succeeded, %2 failed</translation>
    </message>
    <message>
        <source>
输出：符号 %1 · 封装 %2 · 3D %3</source>
        <translation type="vanished">
Output: Symbols %1 · Footprints %2 · 3D %3</translation>
    </message>
    <message>
        <source>成功导出 1 个元器件</source>
        <translation type="vanished">Successfully exported 1 component</translation>
    </message>
    <message>
        <source>成功导出 %1 个元器件</source>
        <translation type="vanished">Successfully exported %1 components</translation>
    </message>
    <message>
        <source>输出：符号 %1 · 封装 %2 · 3D %3</source>
        <translation type="vanished">Output: Symbols %1 · Footprints %2 · 3D %3</translation>
    </message>
    <message>
        <source>耗时：%1</source>
        <translation type="vanished">Duration: %1</translation>
    </message>
</context>
<context>
    <name>TitleBar</name>
    <message>
        <source>显示 EasyKiConverter 自身的下载速度。0 B/s 也可能表示正在读取缓存、转换模型或写入文件。</source>
        <translation>Shows EasyKiConverter's own download speed. 0 B/s can also mean it is reading cached data, converting models, or writing files.</translation>
    </message>
    <message>
        <source>下载 %1</source>
        <translation>Download %1</translation>
    </message>
    <message>
        <location filename="../../src/ui/qml/components/TitleBar.qml" line="73"/>
        <source>v%1</source>
        <translation>v%1</translation>
    </message>
</context>
<context>
    <name>main</name>
    <message>
        <location filename="../../src/utils/CommandLineParser.cpp" line="50"/>
        <source>EasyKiConverter - LCSC/EasyEDA 元件 EDA 库转换工具</source>
        <translation>EasyKiConverter - LCSC/EasyEDA EDA Library Converter</translation>
    </message>
    <message>
        <location filename="../../src/main.cpp" line="439"/>
        <source>错误: 无效的命令行参数</source>
        <translation>Error: Invalid command line arguments</translation>
    </message>
    <message>
        <location filename="../../src/main.cpp" line="455"/>
        <source>错误: 参数值无效</source>
        <translation>Error: Invalid parameter values</translation>
    </message>
    <message>
        <location filename="../../src/main.cpp" line="515"/>
        <source>错误: </source>
        <translation>Error: </translation>
    </message>
    <message>
        <location filename="../../src/main.cpp" line="532"/>
        <source>错误: 无效的 convert 子命令</source>
        <translation>Error: Invalid convert subcommand</translation>
    </message>
    <message>
        <location filename="../../src/main.cpp" line="533"/>
        <source>有效的子命令: bom, component, batch</source>
        <translation>Valid subcommands: bom, component, batch</translation>
    </message>
</context>
<context>
    <name>tst_MainDialogBindings</name>
    <message>
        <source>确认退出</source>
        <translation type="obsolete">Confirm Exit</translation>
    </message>
    <message>
        <source>转换正在进行中。退出将取消当前转换，已导出的文件会保留。确定要退出吗？</source>
        <translation type="obsolete">Conversion is in progress. Exiting will cancel the current conversion, but exported files will be preserved. Are you sure you want to exit?</translation>
    </message>
    <message>
        <source>强制退出</source>
        <translation type="obsolete">Force Exit</translation>
    </message>
    <message>
        <source>继续转换</source>
        <translation type="obsolete">Continue</translation>
    </message>
</context>
  <context>
    <name>LibraryImportViewModel</name>
    <message>
        <source>未指定输入库文件</source>
        <translation>No input library files specified</translation>
    </message>
    <message>
        <source>没有成功导入任何符号</source>
        <translation>No symbols were imported</translation>
    </message>
    <message>
        <source>导入 %1 个符号（失败文件 %2）</source>
        <translation>Imported %1 symbols (%2 failed files)</translation>
    </message>
    <message>
        <source>导入 %1 个符号</source>
        <translation>Imported %1 symbols</translation>
    </message>
    <message>
        <source>请先选择要导出的符号</source>
        <translation>Please select symbols to export first</translation>
    </message>
    <message>
        <source>导出服务不可用</source>
        <translation>Export service is unavailable</translation>
    </message>
  </context>
</TS>
