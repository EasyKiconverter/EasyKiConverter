#include "CliContext.h"

#include "services/ComponentService.h"
#include "services/export/ParallelExportService.h"
#include "utils/PathSecurity.h"
#include "utils/TargetCapabilities.h"

#include <QDebug>

namespace EasyKiConverter {

/**
 * @brief 将命令行 3D 格式文本转换为导出选项枚举。
 * @param format 命令行格式文本。
 * @return 对应的 3D 格式枚举值。
 */
static int model3DFormatFromString(const QString& format) {
    if (format == QStringLiteral("step")) {
        return ExportOptions::MODEL_3D_FORMAT_STEP;
    }
    if (format == QStringLiteral("both")) {
        return ExportOptions::MODEL_3D_FORMAT_BOTH;
    }
    return ExportOptions::MODEL_3D_FORMAT_WRL;
}

/**
 * @brief 创建 CLI 上下文并初始化导出服务。
 * @param parser 命令行参数解析器。
 */
CliContext::CliContext(const CommandLineParser& parser) : m_parser(parser) {
    // 创建服务实例
    m_componentService = new ComponentService();
    m_exportService = new ParallelExportService();
    m_exportService->setComponentService(m_componentService);
}

/**
 * @brief 销毁 CLI 上下文并停止导出服务。
 */
CliContext::~CliContext() {
    if (m_exportService) {
        m_exportService->cancelExport();
        delete m_exportService;
    }
    if (m_componentService) {
        delete m_componentService;
    }
}

/**
 * @brief 将命令行参数转换为导出服务使用的完整选项。
 * @return 完整导出选项。
 */
ExportOptions CliContext::createExportOptions() const {
    return optionsFor(m_parser);
}

/**
 * @brief 预检和实际执行共享相同的参数映射。
 * @param parser 当前命令参数。
 */
ExportOptions CliContext::optionsFor(const CommandLineParser& parser) {
    ExportOptions options;  // 按命令行参数构造的导出选项。

    // 设置输出路径
    options.outputPath = parser.outputDir();
    // 清洗 libName，防止路径穿越（如 ../foo）
    options.libName = PathSecurity::sanitizeFilename(parser.libName());

    // 设置导出类型（CLI 默认：符号库、封装库；3D 模型通过参数启用）
    options.exportSymbol = parser.exportSymbol();
    options.exportFootprint = parser.exportFootprint();
    options.exportModel3D = parser.export3DModel();
    options.exportModel3DFormat = model3DFormatFromString(parser.model3DFormat());
    options.exportPreviewImages = parser.exportPreview();
    options.exportDatasheet = parser.exportDatasheet();

    // 设置默认值
    options.debugMode = parser.isDebugMode();

    // 弱网模式
    options.weakNetworkSupport = parser.weakNetworkSupport();

    // 更新模式
    options.updateMode = parser.updateMode();

    // Altium 引脚电气类型保留（默认 Passive）
    options.preserveAltiumPinTypes = parser.preserveAltiumPinTypes();

    // 3D 模型路径模式
    const QString pathMode = parser.model3DPathMode();  // 3D 模型路径模式文本。
    options.exportModel3DPathMode = (pathMode == QStringLiteral("absolute")) ? ExportOptions::MODEL_3D_PATH_ABSOLUTE
                                                                             : ExportOptions::MODEL_3D_PATH_RELATIVE;

    // 覆盖模式（默认 true，--no-overwrite 禁用）
    options.overwriteExistingFiles = parser.overwriteExistingFiles();

    // 库描述
    options.symbolLibraryDescription = parser.symbolDescription();
    options.footprintLibraryDescription = parser.footprintDescription();

    // 与 CLI 校验和能力查询共用目标格式映射。
    TargetCapability capability;  ///< 当前目标的能力描述。
    if (findTargetCapability(parser.targetFormat(), &capability))
        options.targetFormat = capability.format;
    if (capability.embeddedModel && options.exportModel3D)
        options.exportModel3DFormat = ExportOptions::MODEL_3D_FORMAT_STEP;
    if (options.targetFormat == TargetEdaFormat::Orcad) {
        options.exportFootprint = false;
    }

    return options;
}

}  // namespace EasyKiConverter
