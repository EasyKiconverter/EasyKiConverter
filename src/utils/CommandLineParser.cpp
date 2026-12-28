#include "CommandLineParser.h"

#include "TargetCapabilities.h"

#include <QCoreApplication>
#include <QTextStream>

namespace EasyKiConverter {

// 允许的三维模型导出格式。
static const QStringList VALID_3D_MODEL_FORMATS = {"wrl", "step", "both"};
// 允许的三维模型路径模式。
static const QStringList VALID_3D_PATH_MODES = {"relative", "absolute"};

CommandLineParser::CommandLineParser(int argc, char* argv[])
    : m_debugOption(QStringList() << "d" << "debug", "启用调试模式（显示详细日志和控制台窗口）")
    , m_logLevelOption(QStringList() << "log-level",
                       "设置日志级别 (trace/debug/info/warn/error/fatal)",
                       "level",
                       "info")
    , m_logFileOption(QStringList() << "log-file", "指定日志文件路径", "path")
    , m_configOption(QStringList() << "config", "指定配置文件路径", "path")
    , m_languageOption(QStringList() << "language", "设置界面语言 (zh_CN/en)", "lang", "zh_CN")
    , m_themeOption(QStringList() << "theme", "设置界面主题 (dark/light)", "theme", "dark")
    , m_portableOption(QStringList() << "portable", "便携模式（配置文件保存在程序目录）")
    , m_syncLoggingOption(QStringList() << "sync-logging", "启用同步控制台日志输出（确保彩色日志显示，方便调试）")
    , m_cacheDirOption(QStringList() << "cache-dir", "设置磁盘缓存目录", "path")
    , m_diskCacheLimitOption(QStringList() << "cache-size-mb", "设置磁盘缓存大小限制 (MB)", "mb")
    , m_inputOption(QStringList() << "i" << "input", "输入文件路径 (BOM 表或元器件列表文件)", "path")
    , m_outputOption(QStringList() << "o" << "output", "输出目录路径", "path")
    , m_libNameOption("lib-name", "导出库名称", "name", "EasyKiConverter")
    , m_componentOption(QStringList() << "c" << "component", "LCSC 元器件编号", "id")
    , m_symbolOption("symbol", "导出符号库 (默认: true)")
    , m_footprintOption("footprint", "导出封装库 (默认: true)")
    , m_noSymbolOption("no-symbol", "不导出符号库")
    , m_noFootprintOption("no-footprint", "不导出封装库")
    , m_jsonReportOption("json-report", "将导出结果写入 JSON 文件", "path")
    , m_timeoutOption("timeout", "导出总时限（秒，默认不限制）", "seconds", "0")
    , m_jsonOption("json", "以 JSON 格式输出结果")
    , m_dryRunOption("dry-run", "仅进行本地预检，不发起网络请求或写入文件")
    , m_offlineOption("offline", "禁止网络请求，仅使用本地缓存")
    , m_strictInputOption("strict-input", "发现无效输入时拒绝导出")
    , m_fromReportOption("from-report", "读取导出报告生成只读重试计划", "path")
    , m_requireOption("require", "必须成功或复用的产物，逗号分隔（symbol,footprint,3d）", "types")
    , m_3dModelOption("3d-model", "导出 3D 模型")
    , m_3dModelFormatOption("3d-model-format", "3D 模型格式 (wrl/step/both，默认: wrl)", "format", "wrl")
    , m_datasheetOption("datasheet", "导出数据手册")
    , m_previewOption("preview", "导出预览图")
    , m_progressOption("progress", "显示进度条")
    , m_quietOption(QStringList() << "q" << "quiet", "安静模式，减少输出")
    , m_weakNetworkOption("weak-network", "启用弱网模式（超时翻倍、增加重试次数、降低并发）")
    , m_updateModeOption("update-mode", "更新模式（仅导出缺失或已更改的文件）")
    , m_preservePinTypesOption("preserve-altium-pin-types", "Altium 保留源引脚电气类型")
    , m_passivePinTypesOption("altium-passive-pin-types",
                              "Altium 引脚全部设为 Passive（默认；与保留参数同时使用时优先）")
    , m_3dPathModeOption("3d-path-mode", "3D 模型路径模式 (relative/absolute，默认: relative)", "mode", "relative")
    , m_overwriteOption("no-overwrite", "不覆盖已存在的文件（默认: 覆盖）")
    , m_symbolDescriptionOption("symbol-description", "符号库描述文本", "text")
    , m_footprintDescriptionOption("footprint-description", "封装库描述文本", "text")
    , m_targetFormatOption(
          "target-format",
          "目标 EDA 格式 (kicad/altium/xpedition/allegro/pads/eagle/pcad/cadstar/orcad/librepcb/horizon，默认: kicad)",
          "format",
          "kicad")
    , m_completionOption("completion", "生成 Shell 补全脚本 (bash/zsh/fish)", "shell")
    , m_completeOption("complete", "内部选项：输出动态补全数据", "type") {
    m_parser.setApplicationDescription(
        QCoreApplication::translate("main", "EasyKiConverter - LCSC/EasyEDA 元件 EDA 库转换工具"));

    // Qt 内置的帮助和版本选项
    m_parser.addHelpOption();
    m_parser.addVersionOption();

    // 自定义选项
    setupOptions();

    // CLI 模式选项
    setupCliOptions();

    // 补全选项
    m_parser.addOption(m_completionOption);
    m_parser.addOption(m_completeOption);

    // 设置应用程序参数（用于帮助和版本信息）
    // 重要：在 QCoreApplication 创建前存储参数，以确保 CLI 模式检测可靠
    m_argc = argc;
    m_argv = argv;
}

/**
 * @brief 注册通用应用选项。
 */
void CommandLineParser::setupOptions() {
    // 所有自定义选项（帮助和版本选项已在构造函数中通过 addHelpOption 和 addVersionOption 添加）
    m_parser.addOption(m_debugOption);
    m_parser.addOption(m_logLevelOption);
    m_parser.addOption(m_logFileOption);
    m_parser.addOption(m_configOption);
    m_parser.addOption(m_languageOption);
    m_parser.addOption(m_themeOption);
    m_parser.addOption(m_portableOption);
    m_parser.addOption(m_syncLoggingOption);
    m_parser.addOption(m_cacheDirOption);
    m_parser.addOption(m_diskCacheLimitOption);
}

/**
 * @brief 注册 CLI 转换相关选项。
 */
void CommandLineParser::setupCliOptions() {
    m_parser.addOption(m_inputOption);
    m_parser.addOption(m_outputOption);
    m_parser.addOption(m_libNameOption);
    m_parser.addOption(m_componentOption);
    m_parser.addOption(m_symbolOption);
    m_parser.addOption(m_footprintOption);
    m_parser.addOption(m_noSymbolOption);
    m_parser.addOption(m_noFootprintOption);
    m_parser.addOption(m_jsonReportOption);
    m_parser.addOption(m_timeoutOption);
    m_parser.addOption(m_jsonOption);
    m_parser.addOption(m_dryRunOption);
    m_parser.addOption(m_offlineOption);
    m_parser.addOption(m_strictInputOption);
    m_parser.addOption(m_fromReportOption);
    m_parser.addOption(m_requireOption);
    m_parser.addOption(m_3dModelOption);
    m_parser.addOption(m_3dModelFormatOption);
    m_parser.addOption(m_datasheetOption);
    m_parser.addOption(m_previewOption);
    m_parser.addOption(m_progressOption);
    m_parser.addOption(m_quietOption);
    m_parser.addOption(m_weakNetworkOption);
    m_parser.addOption(m_updateModeOption);
    m_parser.addOption(m_preservePinTypesOption);
    m_parser.addOption(m_passivePinTypesOption);
    m_parser.addOption(m_3dPathModeOption);
    m_parser.addOption(m_overwriteOption);
    m_parser.addOption(m_symbolDescriptionOption);
    m_parser.addOption(m_footprintDescriptionOption);
    m_parser.addOption(m_targetFormatOption);
}

/**
 * @brief 解析保存的命令行参数并识别转换子命令。
 */
bool CommandLineParser::parse() {
    // 重要：使用存储的 argv 而非 QCoreApplication::arguments()
    // 因为此函数可能在 QCoreApplication 创建前被调用
    QStringList args;
    if (m_argv) {
        args.reserve(m_argc);
        for (int i = 0; i < m_argc; ++i) {
            args.append(QString::fromLocal8Bit(m_argv[i]));
        }
    }

    // 保存命令行解析结果。
    bool result = m_parser.parse(args);

    if (result) {
        const QStringList positional = m_parser.positionalArguments();  ///< 不包含选项值的位置参数。
        if (positional.value(0).compare(QStringLiteral("convert"), Qt::CaseInsensitive) == 0) {
            m_hasConvertCommand = true;
            const QString subcommand = positional.value(1).toLower();  ///< 转换输入方式。
            if (subcommand == QStringLiteral("bom")) {
                m_hasBomSubcommand = true;
                m_cliMode = CliMode::ConvertBom;
            } else if (subcommand == QStringLiteral("component")) {
                m_hasComponentSubcommand = true;
                m_cliMode = CliMode::ConvertComponent;
            } else if (subcommand == QStringLiteral("batch")) {
                m_hasBatchSubcommand = true;
                m_cliMode = CliMode::ConvertBatch;
            } else if (subcommand == QStringLiteral("library")) {
                m_hasLibrarySubcommand = true;
                m_cliMode = CliMode::ConvertLibrary;
            }
        }
    }

    return result;
}

/**
 * @brief 返回是否启用了调试模式选项。
 */
bool CommandLineParser::isDebugMode() const {
    return m_parser.isSet(m_debugOption);
}

/**
 * @brief 返回规范化后的日志级别。
 */
QString CommandLineParser::logLevel() const {
    return m_parser.value(m_logLevelOption).toLower();
}

/**
 * @brief 返回日志文件路径。
 */
QString CommandLineParser::logFile() const {
    return m_parser.value(m_logFileOption);
}

/**
 * @brief 返回配置文件路径。
 */
QString CommandLineParser::configFile() const {
    return m_parser.value(m_configOption);
}

/**
 * @brief 返回命令行指定的语言。
 */
QString CommandLineParser::language() const {
    return m_parser.value(m_languageOption);
}

/**
 * @brief 判断用户是否显式设置语言选项。
 * @return 指定 --language 时返回 true。
 */
bool CommandLineParser::isLanguageSet() const {
    return m_parser.isSet(m_languageOption);
}

/**
 * @brief 返回规范化后的主题名称。
 */
QString CommandLineParser::theme() const {
    return m_parser.value(m_themeOption).toLower();
}

/**
 * @brief 判断是否显式设置了主题。
 */
bool CommandLineParser::isThemeSet() const {
    return m_parser.isSet(m_themeOption);
}

/**
 * @brief 判断是否启用了便携模式。
 */
bool CommandLineParser::isPortableMode() const {
    return m_parser.isSet(m_portableOption);
}

/**
 * @brief 判断是否启用了同步日志。
 */
bool CommandLineParser::isSyncLogging() const {
    return m_parser.isSet(m_syncLoggingOption);
}

/**
 * @brief 判断是否显式设置了缓存目录。
 */
bool CommandLineParser::isCacheDirSet() const {
    return m_parser.isSet(m_cacheDirOption);
}

/**
 * @brief 返回命令行指定的缓存目录。
 */
QString CommandLineParser::cacheDir() const {
    return m_parser.value(m_cacheDirOption);
}

/**
 * @brief 判断是否显式设置了磁盘缓存上限。
 */
bool CommandLineParser::isDiskCacheLimitSet() const {
    return m_parser.isSet(m_diskCacheLimitOption);
}

/**
 * @brief 返回磁盘缓存上限，单位为 MB。
 */
int CommandLineParser::diskCacheLimitMB() const {
    return m_parser.value(m_diskCacheLimitOption).toInt();
}

/**
 * @brief 返回通用命令行帮助文本。
 */
QString CommandLineParser::helpText() const {
    return m_parser.helpText() +
           QStringLiteral(
               "\n命令 / Commands:\n  capabilities --json    查询导出能力 / Query export capabilities\n"
               "  convert bom|component|batch|library    转换元器件或符号库 / Export components or libraries\n"
               "  retry-plan --from-report <path> --json    生成重试计划 / Plan retries\n");
}

/**
 * @brief 判断是否请求显示帮助。
 */
bool CommandLineParser::isHelpRequested() const {
    // QCommandLineParser 的 addHelpOption() 会添加一个帮助选项
    // 我们需要检查该选项是否被设置
    return m_parser.isSet("help");
}

/**
 * @brief 判断是否请求显示版本。
 */
bool CommandLineParser::isVersionRequested() const {
    // QCommandLineParser 的 addVersionOption() 会添加一个版本选项
    // 我们需要检查该选项是否被设置
    return m_parser.isSet("version");
}

/**
 * @brief 返回未被选项消费的位置参数。
 */
QStringList CommandLineParser::positionalArguments() const {
    return m_parser.positionalArguments();
}

/**
 * @brief 校验通用选项和 CLI 转换选项的组合是否合法。
 */
bool CommandLineParser::validate() const {
    return validationError().isEmpty();
}

/**
 * @brief 汇总命令行参数校验错误，供 CLI 调用方展示。
 */
QString CommandLineParser::validationError() const {
    // 收集所有命令行参数校验错误。
    QStringList errors;  ///< 命令行参数校验错误列表。

    const QList<QCommandLineOption> singleValueOptions = {///< 单值参数集合。
                                                          m_logLevelOption,
                                                          m_logFileOption,
                                                          m_configOption,
                                                          m_languageOption,
                                                          m_themeOption,
                                                          m_cacheDirOption,
                                                          m_diskCacheLimitOption,
                                                          m_inputOption,
                                                          m_outputOption,
                                                          m_libNameOption,
                                                          m_componentOption,
                                                          m_jsonReportOption,
                                                          m_timeoutOption,
                                                          m_requireOption,
                                                          m_3dModelFormatOption,
                                                          m_3dPathModeOption,
                                                          m_symbolDescriptionOption,
                                                          m_footprintDescriptionOption,
                                                          m_targetFormatOption,
                                                          m_completionOption,
                                                          m_completeOption};
    for (const QCommandLineOption& option : singleValueOptions) {
        if (m_parser.values(option).size() > 1) {
            // 库转换允许重复 -i 指定多个输入文件。
            const bool allowRepeatedInput =
                m_cliMode == CliMode::ConvertLibrary && option.names().contains(QStringLiteral("input"));
            if (!allowRepeatedInput)
                errors.append(QStringLiteral("选项不能重复指定: --%1").arg(option.names().last()));
        }
    }
    if (m_parser.values(m_fromReportOption).size() > 1)
        errors.append(QStringLiteral("选项不能重复指定: --from-report"));
    if (m_parser.positionalArguments().value(0) == QStringLiteral("retry-plan")) {
        if (m_parser.positionalArguments().size() != 1 || fromReport().trimmed().isEmpty())
            errors.append(QStringLiteral("重试计划需要 --from-report 和单个命令"));
        for (const QString& option : m_parser.optionNames()) {
            if (option != QStringLiteral("from-report") && option != QStringLiteral("json"))
                errors.append(QStringLiteral("重试计划不支持选项: --%1").arg(option));
        }
    } else if (m_parser.isSet(m_fromReportOption)) {
        errors.append(QStringLiteral("--from-report 只能用于 retry-plan"));
    }

    if (m_parser.positionalArguments().value(0) == QStringLiteral("capabilities")) {
        for (const QString& option : m_parser.optionNames()) {
            if (option != QStringLiteral("json"))
                errors.append(QStringLiteral("能力查询不支持选项: --%1").arg(option));
        }
    }

    // 检查日志级别
    if (m_parser.isSet(m_logLevelOption)) {
        // 获取用户指定的日志级别。
        QString level = logLevel();
        // 定义允许的日志级别集合。
        QStringList validLevels = {"trace", "debug", "info", "warn", "error", "fatal"};
        if (!validLevels.contains(level)) {
            errors.append(QCoreApplication::translate("CommandLineParser", "无效的日志级别: %1（有效值: %2）")
                              .arg(level)
                              .arg(validLevels.join(", ")));
        }
    }

    // 检查语言设置
    if (m_parser.isSet(m_languageOption)) {
        // 获取用户指定的界面语言。
        QString lang = language();
        // 定义允许的界面语言集合。
        QStringList validLangs = {"zh_CN", "en"};
        if (!validLangs.contains(lang)) {
            errors.append(QCoreApplication::translate("CommandLineParser", "无效的语言设置: %1（有效值: %2）")
                              .arg(lang)
                              .arg(validLangs.join(", ")));
        }
    }

    // 检查主题设置
    if (m_parser.isSet(m_themeOption)) {
        // 获取用户指定的界面主题。
        QString theme = this->theme();
        // 定义允许的界面主题集合。
        QStringList validThemes = {"dark", "light"};
        if (!validThemes.contains(theme)) {
            errors.append(QCoreApplication::translate("CommandLineParser", "无效的主题设置: %1（有效值: %2）")
                              .arg(theme)
                              .arg(validThemes.join(", ")));
        }
    }

    // CLI 模式验证错误
    if (m_parser.isSet(m_cacheDirOption) && cacheDir().trimmed().isEmpty()) {
        errors.append(QCoreApplication::translate("CommandLineParser", "缓存目录不能为空"));
    }

    if (m_parser.isSet(m_diskCacheLimitOption)) {
        // 保存磁盘缓存大小的解析状态。
        bool ok = false;
        // 读取用户指定的磁盘缓存大小。
        const int sizeMB = m_parser.value(m_diskCacheLimitOption).toInt(&ok);
        if (!ok || sizeMB <= 0) {
            errors.append(
                QCoreApplication::translate("CommandLineParser", "磁盘缓存大小必须是大于 0 的整数（单位: MB）"));
        }
    }

    // CLI 模式验证错误
    if (isCliMode()) {
        if (m_parser.positionalArguments().size() != 2)
            errors.append(QStringLiteral("转换命令包含多余的位置参数"));
        if (m_cliMode == CliMode::ConvertComponent && m_parser.isSet(m_inputOption))
            errors.append(QStringLiteral("单个元器件转换不支持 --input；请使用 --component"));
        if ((m_cliMode == CliMode::ConvertBom || m_cliMode == CliMode::ConvertBatch) &&
            m_parser.isSet(m_componentOption))
            errors.append(QStringLiteral("BOM 和列表转换不支持 --component；请使用 --input"));
        if (m_cliMode == CliMode::ConvertLibrary && m_parser.isSet(m_componentOption))
            errors.append(QStringLiteral("库转换不支持 --component；请使用 --input 指定库文件"));
        bool validTimeout = false;  ///< 超时参数是否为可接受的整数。
        const int timeout = m_parser.value(m_timeoutOption).toInt(&validTimeout);  ///< 用户指定的总时限。
        if (!validTimeout || timeout < 0 || timeout > 2147483)
            errors.append(QStringLiteral("--timeout 必须是 0 到 2147483 的整数秒"));
        if (m_parser.isSet(m_jsonReportOption) && jsonReportPath().trimmed().isEmpty())
            errors.append(QStringLiteral("JSON 报告路径不能为空"));
        if (m_parser.isSet(m_requireOption) && requiredOutputs().isEmpty())
            errors.append(QStringLiteral("必需产物列表不能为空"));
        QStringList targets;  ///< 能力表提供的稳定目标标识。
        for (const auto& target : targetCapabilities())
            targets.append(target.id);
        TargetCapability capability;  ///< 当前目标的能力描述。
        const bool targetKnown = findTargetCapability(targetFormat(), &capability);  ///< 是否识别目标。
        if (!targetKnown)
            errors.append(QStringLiteral("无效的目标格式: %1（有效值: %2）").arg(targetFormat(), targets.join(", ")));
        if (targetKnown && updateMode() && !capability.writeModes.contains(QStringLiteral("update")))
            errors.append(QStringLiteral("所选目标不支持更新模式: %1").arg(targetFormat()));
        if (targetKnown && export3DModel() && m_parser.isSet(m_3dModelFormatOption) &&
            !capability.modelFormats.contains(model3DFormat()))
            errors.append(QStringLiteral("所选目标不支持 3D 格式 %1（有效值: %2）")
                              .arg(model3DFormat(), capability.modelFormats.join(", ")));
        if (m_parser.isSet(m_3dModelFormatOption) && !export3DModel())
            errors.append(QStringLiteral("--3d-model-format 需要启用 --3d-model"));
        if (targetKnown && capability.embeddedModel && m_parser.isSet(m_3dPathModeOption))
            errors.append(QStringLiteral("所选目标嵌入 3D 模型，不支持指定模型路径模式"));
        for (const QString& required : requiredOutputs()) {
            if (required != QStringLiteral("symbol") && required != QStringLiteral("footprint") &&
                required != QStringLiteral("3d"))
                errors.append(QStringLiteral("无效的必需产物: %1").arg(required));
            else if ((required == QStringLiteral("symbol") && !exportSymbol()) ||
                     (required == QStringLiteral("footprint") && (!exportFootprint() || !capability.footprint)) ||
                     (required == QStringLiteral("3d") && !export3DModel()))
                errors.append(QStringLiteral("必需产物没有启用: %1").arg(required));
        }
        if (m_parser.isSet(m_symbolOption) && m_parser.isSet(m_noSymbolOption))
            errors.append(QStringLiteral("--symbol 和 --no-symbol 不能同时使用"));
        if (m_parser.isSet(m_footprintOption) && m_parser.isSet(m_noFootprintOption))
            errors.append(QStringLiteral("--footprint 和 --no-footprint 不能同时使用"));
        if (!exportSymbol() && (!exportFootprint() || targetFormat() == QStringLiteral("orcad")) && !export3DModel() &&
            !exportPreview() && !exportDatasheet())
            errors.append(QStringLiteral("至少选择一种导出内容"));
        if (targetFormat() == QStringLiteral("orcad") && m_parser.isSet(m_footprintOption))
            errors.append(QStringLiteral("OrCAD 暂不支持封装导出，请使用 --no-footprint"));
        if (export3DModel() && !exportFootprint() &&
            (targetFormat() == QStringLiteral("altium") || targetFormat() == QStringLiteral("allegro") ||
             targetFormat() == QStringLiteral("librepcb") || targetFormat() == QStringLiteral("horizon")))
            errors.append(QStringLiteral("所选目标将 3D 模型嵌入封装，不能同时使用 --3d-model 和 --no-footprint"));
        if (export3DModel() && m_parser.isSet(m_3dModelFormatOption) &&
            (targetFormat() == QStringLiteral("altium") || targetFormat() == QStringLiteral("allegro") ||
             targetFormat() == QStringLiteral("librepcb") || targetFormat() == QStringLiteral("horizon")) &&
            model3DFormat() != QStringLiteral("step"))
            errors.append(QStringLiteral("所选目标的 3D 模型仅支持 STEP，请使用 --3d-model-format step"));
        if (m_parser.isSet(m_3dModelFormatOption)) {
            // 获取用户指定的三维模型格式。
            const QString format = model3DFormat();
            if (!VALID_3D_MODEL_FORMATS.contains(format)) {
                errors.append(QCoreApplication::translate("CommandLineParser", "无效的 3D 模型格式: %1（有效值: %2）")
                                  .arg(format)
                                  .arg(VALID_3D_MODEL_FORMATS.join(", ")));
            }
        }

        if (m_parser.isSet(m_3dPathModeOption)) {
            // 获取用户指定的三维模型路径模式。
            const QString pathMode = model3DPathMode();
            if (!VALID_3D_PATH_MODES.contains(pathMode)) {
                errors.append(
                    QCoreApplication::translate("CommandLineParser", "无效的 3D 模型路径模式: %1（有效值: %2）")
                        .arg(pathMode, VALID_3D_PATH_MODES.join(", ")));
            }
        }

        if (!m_parser.isSet(m_outputOption) || outputDir().trimmed().isEmpty()) {
            errors.append(QCoreApplication::translate("CommandLineParser", "CLI 模式必须指定输出目录 (-o/--output)"));
        }

        if (m_cliMode == CliMode::ConvertBom && (!m_parser.isSet(m_inputOption) || inputFile().trimmed().isEmpty())) {
            errors.append(QCoreApplication::translate("CommandLineParser", "BOM 表转换必须指定输入文件 (-i/--input)"));
        }

        if (m_cliMode == CliMode::ConvertComponent &&
            (!m_parser.isSet(m_componentOption) || componentId().trimmed().isEmpty())) {
            errors.append(
                QCoreApplication::translate("CommandLineParser", "单个元器件转换必须指定 LCSC 编号 (-c/--component)"));
        }

        if (m_cliMode == CliMode::ConvertBatch && (!m_parser.isSet(m_inputOption) || inputFile().trimmed().isEmpty())) {
            errors.append(QCoreApplication::translate("CommandLineParser", "批量转换必须指定输入文件 (-i/--input)"));
        }

        if (m_cliMode == CliMode::ConvertLibrary) {
            QStringList libraryInputs;  ///< 库转换输入文件列表。
            for (const QString& path : inputFiles()) {  // 当前输入路径。
                if (!path.trimmed().isEmpty())
                    libraryInputs.append(path.trimmed());
            }
            if (libraryInputs.isEmpty()) {
                errors.append(
                    QCoreApplication::translate("CommandLineParser", "库转换必须指定至少一个输入文件 (-i/--input)"));
            }
        }
    }

    if (isCompletionRequested() && !QStringList({QStringLiteral("bash"), QStringLiteral("zsh"), QStringLiteral("fish")})
                                        .contains(completionShell()))
        errors.append(QStringLiteral("无效的补全 shell：%1（有效值: bash, zsh, fish）").arg(completionShell()));
    return errors.join("\n");
}

// ========== CLI 模式相关方法实现 ==========

/**
 * @brief 判断当前是否进入 CLI 转换模式。
 */
bool CommandLineParser::isCliMode() const {
    return m_cliMode != CliMode::None;
}

/**
 * @brief 返回已识别的 CLI 转换模式。
 */
CommandLineParser::CliMode CommandLineParser::cliMode() const {
    return m_cliMode;
}

/**
 * @brief 返回 CLI 输入文件路径。
 */
QString CommandLineParser::inputFile() const {
    return m_parser.value(m_inputOption);
}

/**
 * @brief 获取全部输入文件路径（库转换可指定多个 -i）。
 * @return 输入文件路径列表，保持命令行顺序。
 */
QStringList CommandLineParser::inputFiles() const {
    return m_parser.values(m_inputOption);
}

/**
 * @brief 返回 CLI 输出目录路径。
 */
QString CommandLineParser::outputDir() const {
    return m_parser.value(m_outputOption);
}

/**
 * @brief 返回 CLI 导出库名称。
 */
QString CommandLineParser::libName() const {
    return m_parser.value(m_libNameOption);
}

/**
 * @brief 返回 CLI 指定的元器件编号。
 */
QString CommandLineParser::componentId() const {
    return m_parser.value(m_componentOption);
}

/**
 * @brief 返回符号导出开关，未设置时默认开启。
 */
bool CommandLineParser::exportSymbol() const {
    return !m_parser.isSet(m_noSymbolOption);
}

/**
 * @brief 返回封装导出开关，未设置时默认开启。
 */
bool CommandLineParser::exportFootprint() const {
    return !m_parser.isSet(m_noFootprintOption);
}

/**
 * @brief 返回三维模型导出开关。
 */
bool CommandLineParser::export3DModel() const {
    // --3d-model 是 flag 选项，默认 false（未设置则不导出 3D 模型）
    return m_parser.isSet(m_3dModelOption);
}

/**
 * @brief 返回规范化后的三维模型格式。
 */
QString CommandLineParser::model3DFormat() const {
    return m_parser.value(m_3dModelFormatOption).toLower();
}

/**
 * @brief 返回数据手册导出开关。
 */
bool CommandLineParser::exportDatasheet() const {
    return m_parser.isSet(m_datasheetOption);
}

/**
 * @brief 返回预览图导出开关。
 */
bool CommandLineParser::exportPreview() const {
    return m_parser.isSet(m_previewOption);
}

/**
 * @brief 返回进度显示开关。
 */
bool CommandLineParser::showProgress() const {
    return m_parser.isSet(m_progressOption);
}

/**
 * @brief 返回安静模式开关。
 */
bool CommandLineParser::isQuietMode() const {
    return m_parser.isSet(m_quietOption);
}

/**
 * @brief 返回弱网络适配开关。
 */
bool CommandLineParser::weakNetworkSupport() const {
    return m_parser.isSet(m_weakNetworkOption);
}

/**
 * @brief 返回更新导出模式开关。
 */
bool CommandLineParser::updateMode() const {
    return m_parser.isSet(m_updateModeOption);
}

/**
 * @brief 返回 Altium 引脚电气类型保留开关。
 */
bool CommandLineParser::preserveAltiumPinTypes() const {
    // 两个互斥选项同时出现时，明确选择 Passive 的参数优先。
    return m_parser.isSet(m_preservePinTypesOption) && !m_parser.isSet(m_passivePinTypesOption);
}

/**
 * @brief 返回规范化后的三维模型路径模式。
 */
QString CommandLineParser::model3DPathMode() const {
    return m_parser.value(m_3dPathModeOption).toLower();
}

/**
 * @brief 返回是否允许覆盖已有文件。
 */
bool CommandLineParser::overwriteExistingFiles() const {
    // 默认 true，--no-overwrite 禁用
    return !m_parser.isSet(m_overwriteOption);
}

/**
 * @brief 返回符号库描述文本。
 */
QString CommandLineParser::symbolDescription() const {
    return m_parser.value(m_symbolDescriptionOption);
}

/**
 * @brief 返回封装库描述文本。
 */
QString CommandLineParser::footprintDescription() const {
    return m_parser.value(m_footprintDescriptionOption);
}

/**
 * @brief 返回规范化后的目标 EDA 格式。
 */
QString CommandLineParser::targetFormat() const {
    return m_parser.value(m_targetFormatOption).toLower();
}

/**
 * @brief 生成 CLI 子命令、选项和示例的帮助文本。
 */
QString CommandLineParser::cliHelpText() const {
    // 保存生成的 CLI 帮助文本。
    QString help;
    QTextStream stream(&help);

    stream << QCoreApplication::translate("CommandLineParser", "EasyKiConverter CLI 模式") << "\n\n";
    stream << QCoreApplication::translate("CommandLineParser", "用法:") << "\n";
    stream << "  easykiconverter convert " << QCoreApplication::translate("CommandLineParser", "<子命令> [选项]")
           << "\n\n";
    stream << QCoreApplication::translate("CommandLineParser", "子命令:") << "\n";
    stream << "  bom        " << QCoreApplication::translate("CommandLineParser", "转换 BOM 表文件") << "\n";
    stream << "  component  " << QCoreApplication::translate("CommandLineParser", "转换单个元器件（通过 LCSC 编号）")
           << "\n";
    stream << "  batch      "
           << QCoreApplication::translate("CommandLineParser", "批量转换元器件（通过元器件列表文件）") << "\n";
    stream << "  library    " << QCoreApplication::translate("CommandLineParser", "转换符号库文件（可指定多个输入库）")
           << "\n\n";
    stream << QCoreApplication::translate("CommandLineParser", "选项:") << "\n";
    stream << "  -i, --input <path>      "
           << QCoreApplication::translate("CommandLineParser", "输入文件路径（BOM、列表或符号库；库转换可重复指定）")
           << "\n";
    stream << "  -o, --output <path>     " << QCoreApplication::translate("CommandLineParser", "输出目录路径（必需）")
           << "\n";
    stream << "  --lib-name <name>       "
           << QCoreApplication::translate("CommandLineParser", "导出库名称（默认: EasyKiConverter）") << "\n";
    stream << "  -c, --component <id>    " << QCoreApplication::translate("CommandLineParser", "LCSC 元器件编号")
           << "\n";
    stream << "  --symbol                "
           << QCoreApplication::translate("CommandLineParser", "导出符号库（默认: true）") << "\n";
    stream << "  --footprint             "
           << QCoreApplication::translate("CommandLineParser", "导出封装库（默认: true）") << "\n";
    stream << "  --no-symbol             不导出符号\n";
    stream << "  --no-footprint          不导出封装\n";
    stream << "  --target-format <id>    目标格式（默认: kicad）\n";
    stream << "  --json                  输出机器可读 JSON\n";
    stream << "  --dry-run               仅执行本地预检\n";
    stream << "  --offline               禁止网络请求，使用现有缓存\n";
    stream << "  --strict-input          拒绝无效编号\n";
    stream << "  --require <types>       必需产物（symbol,footprint,3d）\n";
    stream << "  --timeout <seconds>     导出超时秒数（0 表示不限制）\n";
    stream << "  --3d-model              " << QCoreApplication::translate("CommandLineParser", "导出 3D 模型") << "\n";
    stream << "  --3d-model-format <fmt> "
           << QCoreApplication::translate("CommandLineParser", "3D 模型格式（wrl/step/both，默认: wrl）") << "\n";
    stream << "  --datasheet             " << QCoreApplication::translate("CommandLineParser", "导出数据手册") << "\n";
    stream << "  --preview               " << QCoreApplication::translate("CommandLineParser", "导出预览图") << "\n";
    stream << "  --cache-dir <path>      " << QCoreApplication::translate("CommandLineParser", "设置磁盘缓存目录")
           << "\n";
    stream << "  --cache-size-mb <mb>    "
           << QCoreApplication::translate("CommandLineParser", "设置磁盘缓存大小限制 (MB)") << "\n";
    stream << "  --progress              " << QCoreApplication::translate("CommandLineParser", "显示进度条") << "\n";
    stream << "  -q, --quiet             " << QCoreApplication::translate("CommandLineParser", "安静模式，减少输出")
           << "\n";
    stream << "  --weak-network          "
           << QCoreApplication::translate("CommandLineParser", "启用弱网模式（超时翻倍、增加重试、降低并发）") << "\n";
    stream << "  --update-mode           "
           << QCoreApplication::translate("CommandLineParser", "更新模式（仅导出缺失或已更改的文件）") << "\n";
    stream << "  --3d-path-mode <mode>   "
           << QCoreApplication::translate("CommandLineParser", "3D 模型路径模式（relative/absolute，默认: relative）")
           << "\n";
    stream << "  --no-overwrite          "
           << QCoreApplication::translate("CommandLineParser", "不覆盖已存在的文件（默认: 覆盖）") << "\n";
    stream << "  --symbol-description <t> " << QCoreApplication::translate("CommandLineParser", "符号库描述文本")
           << "\n";
    stream << "  --footprint-description <t> " << QCoreApplication::translate("CommandLineParser", "封装库描述文本")
           << "\n\n";
    stream << QCoreApplication::translate("CommandLineParser", "示例:") << "\n";
    stream << "  # " << QCoreApplication::translate("CommandLineParser", "转换 BOM 表") << "\n";
    stream << "  easykiconverter convert bom -i my_project.xlsx -o ./kicad_libs\n\n";
    stream << "  # " << QCoreApplication::translate("CommandLineParser", "转换单个元器件") << "\n";
    stream << "  easykiconverter convert component -c C12345 -o ./output\n\n";
    stream << "  # " << QCoreApplication::translate("CommandLineParser", "批量转换") << "\n";
    stream << "  easykiconverter convert batch -i components.txt -o ./output --3d-model\n\n";
    stream << "  # " << QCoreApplication::translate("CommandLineParser", "转换符号库") << "\n";
    stream << "  easykiconverter convert library -i device.kicad_sym -o ./output --target-format altium\n";

    return help;
}

// ========== 补全相关方法实现 ==========

/**
 * @brief 判断是否请求生成补全脚本。
 */
bool CommandLineParser::isCompletionRequested() const {
    return m_parser.isSet(m_completionOption);
}

/**
 * @brief 返回规范化后的补全 Shell 类型。
 */
QString CommandLineParser::completionShell() const {
    return m_parser.value(m_completionOption).toLower();
}

/**
 * @brief 判断是否请求执行补全查询。
 */
bool CommandLineParser::isCompleteRequested() const {
    return m_parser.isSet(m_completeOption);
}

/**
 * @brief 返回补全查询类型。
 */
QString CommandLineParser::completeType() const {
    return m_parser.value(m_completeOption).toLower();
}

/**
 * @brief 判断命令行是否包含 convert 主命令。
 */
bool CommandLineParser::hasConvertCommand() const {
    return m_hasConvertCommand;
}

}  // namespace EasyKiConverter
