#include "CliMachine.h"

#include "CliContext.h"
#include "FileReader.h"
#include "core/ExporterFactory.h"
#include "core/network/INetworkClient.h"
#include "services/BomParser.h"
#include "services/ConfigService.h"
#include "services/LibraryConversionPlan.h"
#include "services/export/LocalFootprintValidation.h"
#include "utils/CommandLineParser.h"
#include "utils/PathSecurity.h"
#include "utils/TargetCapabilities.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTextStream>

#include <filesystem>

namespace EasyKiConverter {

/**
 * @brief 从已保存报告生成只读、保守的重试计划。
 * @param path 报告路径。
 * @param version 程序版本。
 * @param error 接收读取或格式错误。
 * @return 版本化计划或错误结果。
 */
QJsonObject CliMachine::retryPlan(const QString& path, const QString& version, QString& error) {
    QFile file(path);  ///< 待读取的导出报告。
    if (!file.open(QIODevice::ReadOnly))
        error = QStringLiteral("无法打开报告: %1").arg(path);
    QJsonParseError parseError;  ///< 报告 JSON 的解析状态。
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);  ///< 解析后的报告。
    const QJsonObject report = document.object();  ///< 报告对象。
    if (error.isEmpty() && (parseError.error != QJsonParseError::NoError || !document.isObject() ||
                            report.value(QStringLiteral("schema_version")).toInt() != 1 ||
                            !report.value(QStringLiteral("components")).isObject()))
        error = QStringLiteral("报告格式或版本无效");
    QJsonArray retryItems;  ///< 明确标记为临时故障的产物。
    QJsonArray existingOutputs;  ///< 已生成或复用的产物。
    int nonRetryableFailures = 0;  ///< 未被选入重试的失败产物数。
    int skippedOutputs = 0;  ///< 已跳过的产物数。
    const QJsonObject components = report.value(QStringLiteral("components")).toObject();  ///< 逐器件结果。
    for (auto component = components.constBegin(); error.isEmpty() && component != components.constEnd(); ++component) {
        if (!BomParser::validateId(component.key()) || !component.value().isObject()) {
            error = QStringLiteral("报告包含无效器件结果: %1").arg(component.key());
            break;
        }
        const QJsonObject outputs = component.value().toObject();  ///< 当前器件的产物结果。
        for (auto output = outputs.constBegin(); output != outputs.constEnd(); ++output) {
            if (!output.value().isObject()) {
                error = QStringLiteral("报告包含无效产物结果");
                break;
            }
            const QJsonObject detail = output.value().toObject();  ///< 当前产物的状态详情。
            if (!detail.value(QStringLiteral("status")).isString() ||
                !detail.value(QStringLiteral("retryable")).isBool() ||
                !detail.value(QStringLiteral("reason_code")).isString()) {
                error = QStringLiteral("报告产物缺少状态或重试字段");
                break;
            }
            const QString status = detail.value(QStringLiteral("status")).toString();  ///< 当前产物状态。
            if (status == QStringLiteral("success") || status == QStringLiteral("reused"))
                existingOutputs.append(
                    QJsonObject{{QStringLiteral("component_id"), component.key()},
                                {QStringLiteral("output"), output.key()},
                                {QStringLiteral("path"), detail.value(QStringLiteral("path"))},
                                {QStringLiteral("generated_paths"), detail.value(QStringLiteral("generated_paths"))},
                                {QStringLiteral("reused_paths"), detail.value(QStringLiteral("reused_paths"))},
                                {QStringLiteral("status"), status}});
            const QString reason = detail.value(QStringLiteral("reason_code")).toString();  ///< 产物原因码。
            const QString networkReason =
                detail.value(QStringLiteral("network_reason_code")).toString();  ///< 网络原因码。
            const bool permanent =
                reason == QStringLiteral("no_model_uuid") || reason == QStringLiteral("http_not_found") ||
                reason == QStringLiteral("offline_cache_miss") || reason == QStringLiteral("output_reused") ||
                networkReason == QStringLiteral("http_not_found") ||
                networkReason == QStringLiteral("offline_cache_miss");  ///< 明确不能自动重试的原因。
            const auto isTemporary = [](const QString& code) {
                return code == QStringLiteral("timeout") || code == QStringLiteral("http_rate_limited") ||
                       code == QStringLiteral("http_server_error");
            };  ///< 只接受明确的临时故障原因码。
            const bool temporary = isTemporary(reason) || isTemporary(networkReason);  ///< 是否为可确认的临时故障。
            if (status == QStringLiteral("skipped"))
                ++skippedOutputs;
            if ((status == QStringLiteral("failed") || status == QStringLiteral("cancelled")) &&
                detail.value(QStringLiteral("retryable")).toBool() && !permanent && temporary)
                retryItems.append(QJsonObject{
                    {QStringLiteral("component_id"), component.key()},
                    {QStringLiteral("output"), output.key()},
                    {QStringLiteral("reason_code"), detail.value(QStringLiteral("reason_code"))},
                    {QStringLiteral("network_reason_code"), detail.value(QStringLiteral("network_reason_code"))}});
            else if (status == QStringLiteral("failed") || status == QStringLiteral("cancelled"))
                ++nonRetryableFailures;
        }
    }
    if (!error.isEmpty())
        return CliMachine::error(version, QStringLiteral("invalid_report"), error);
    const QString target = report.value(QStringLiteral("target")).toString();  ///< 报告中的目标格式。
    TargetCapability capability;  ///< 与导出器共用的目标能力。
    const bool knownTarget = findTargetCapability(target, &capability);  ///< 是否可识别目标格式。
    const bool hasMetadata =  ///< 是否具有目标与路径信息。
        knownTarget && report.value(QStringLiteral("write_mode")).isString() &&
        report.value(QStringLiteral("output_dir")).isString();
    const bool incremental =  ///< 是否支持追加。
        knownTarget && capability.writeModes.contains(QStringLiteral("append"));
    return {{QStringLiteral("schema_version"), 1},
            {QStringLiteral("program_version"), version},
            {QStringLiteral("status"), QStringLiteral("planned")},
            {QStringLiteral("source_status"), report.value(QStringLiteral("status"))},
            {QStringLiteral("target"), target.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(target)},
            {QStringLiteral("write_mode"), report.value(QStringLiteral("write_mode"))},
            {QStringLiteral("output_dir"), report.value(QStringLiteral("output_dir"))},
            {QStringLiteral("retry_items"), retryItems},
            {QStringLiteral("existing_outputs"), existingOutputs},
            {QStringLiteral("non_retryable_failure_count"), nonRetryableFailures},
            {QStringLiteral("skipped_count"), skippedOutputs},
            {QStringLiteral("replacement_scope"), QStringLiteral("unknown")},
            {QStringLiteral("in_place_safe"), false},
            {QStringLiteral("strategy"),
             hasMetadata ? QStringLiteral("new_directory") : QStringLiteral("insufficient_information")},
            {QStringLiteral("in_place_strategy"),
             !hasMetadata  ? QStringLiteral("insufficient_information")
             : incremental ? QStringLiteral("incremental_requires_review")
                           : QStringLiteral("full_rebuild_required")},
            {QStringLiteral("supports_incremental"), incremental},
            {QStringLiteral("input_components"), report.value(QStringLiteral("input_components"))},
            {QStringLiteral("selected_outputs"), report.value(QStringLiteral("selected_outputs"))},
            {QStringLiteral("reason"), QStringLiteral("无法仅凭部分重试结果保证原库及其他产物不被替换")}};
}

/**
 * @brief 解析现有父目录的符号链接，保留尚未创建的路径部分。
 * @param path 待解析的路径。
 * @param depth 当前符号链接解析层数。
 * @return 规范化的绝对路径；链接循环或无法解析时为空。
 */
static QString resolvedPath(const QString& path, int depth = 0) {
    if (depth >= 32)
        return {};
    QFileInfo current(QFileInfo(path).absoluteFilePath());  ///< 当前待查找的路径。
    QStringList missing;  ///< 尚不存在的路径分量。
    while (!current.exists() && !current.isSymLink()) {
        missing.prepend(current.fileName());
        const QString parent = current.dir().absolutePath();  ///< 当前路径的父目录。
        if (parent == current.absoluteFilePath())
            break;
        current.setFile(parent);
    }
    const QString canonical = current.canonicalFilePath();  ///< 可解析的现有路径。
    QString result = canonical;  ///< 解析后的路径。
    if (result.isEmpty() && current.isSymLink()) {
        const QString target = current.symLinkTarget();  ///< 尚未存在的符号链接目标。
        if (target.isEmpty())
            return {};
        result = resolvedPath(target, depth + 1);
    } else if (result.isEmpty()) {
        result = current.absoluteFilePath();
    }
    if (result.isEmpty())
        return {};
    for (const QString& part : missing)
        result = QDir(result).filePath(part);
    return QDir::cleanPath(result);
}

/**
 * @brief 解析已有符号链接并返回绝对路径。
 * @param path 待解析的路径。
 * @return 路径无法解析时返回空字符串。
 */
QString CliMachine::resolvePath(const QString& path) {
    return resolvedPath(path);
}

/**
 * @brief 只计算本次 CLI 使用的配置文件路径，不读取或创建文件。
 * @param parser 已解析的命令行参数。
 * @return 显式、便携或默认配置文件路径。
 */
static QString selectedConfigPath(const CommandLineParser& parser) {
    if (!parser.configFile().isEmpty())
        return parser.configFile();
    if (parser.isPortableMode())
        return ConfigService::portableConfigPath();
    return ConfigService::defaultConfigPath();
}

/**
 * @brief 生成可机器读取的已接入目标格式列表。
 * @param version 程序版本。
 * @return 版本化能力对象。
 */
QJsonObject CliMachine::capabilities(const QString& version) {
    QJsonArray targets;  ///< 各目标的可用能力。
    for (const auto& capability : targetCapabilities()) {
        QJsonArray outputs{QStringLiteral("symbol")};  ///< 目标支持的产物类型。
        if (capability.footprint)
            outputs.append(QStringLiteral("footprint"));
        // 三维能力按声明表输出，不因导出器存在而宣称支持。
        if (capability.model3D)
            outputs.append(QStringLiteral("3d"));
        outputs.append(QStringLiteral("preview"));
        outputs.append(QStringLiteral("datasheet"));
        const auto route = targetRouting(capability.format);  ///< 与实际写入器共用的本地能力。
        const QJsonObject local{{"symbol_only", true},
                                {"footprint_only", route.footprint()},
                                {"combined", route.combined()},
                                {"component",
                                 route.combined()    ? "limited"
                                 : route.footprint() ? "separate"
                                                     : "unsupported"},
                                {"multipart", route.multipart ? "limited" : "unsupported"},
                                {"model_mode",
                                 route.embedded()                                ? "embedded_step"
                                 : route.models == LocalModelMode::ExternalFiles ? "external_files"
                                                                                 : "unsupported"},
                                {"append", capability.writeModes.contains("append")},
                                {"update", capability.writeModes.contains("update")},
                                {"retry", route.retry}};  ///< 本地文件转换能力不能等同于在线下载能力。
        targets.append(
            QJsonObject{{QStringLiteral("id"), capability.id},
                        {"library", local},
                        {QStringLiteral("availability"),
                         capability.publiclyVisible ? QStringLiteral("public") : QStringLiteral("experimental")},
                        {QStringLiteral("outputs"), outputs},
                        {QStringLiteral("write_modes"), QJsonArray::fromStringList(capability.writeModes)},
                        {QStringLiteral("model_in_footprint"), capability.embeddedModel},
                        {QStringLiteral("model3d"), capability.model3D},
                        {QStringLiteral("model_formats"), QJsonArray::fromStringList(capability.modelFormats)}});
    }
    return {
        {QStringLiteral("schema_version"), 1},
        {QStringLiteral("program_version"), version},
        {QStringLiteral("commands"),
         QJsonArray{
             QStringLiteral("component"), QStringLiteral("bom"), QStringLiteral("batch"), QStringLiteral("library")}},
        {QStringLiteral("targets"), targets}};
}

/**
 * @brief 生成稳定结构的机器可读错误。
 * @param version 程序版本。
 * @param code 错误分类。
 * @param message 错误说明。
 * @return JSON 错误对象。
 */
QJsonObject CliMachine::error(const QString& version, const QString& code, const QString& message) {
    return {{QStringLiteral("schema_version"), 1},
            {QStringLiteral("program_version"), version},
            {QStringLiteral("status"), QStringLiteral("failed")},
            {QStringLiteral("reason_code"), code},
            {QStringLiteral("message"), message}};
}

/**
 * @brief 分类结构化网络错误，不依赖用户可见文本。
 * @param diagnostic 请求的结构化诊断。
 * @param retryable 接收是否可重试的结果。
 * @return 稳定原因码。
 */
QString CliMachine::networkReason(const NetworkDiagnostic& diagnostic, bool* retryable) {
    if (retryable)
        *retryable = false;
    if (diagnostic.wasCanceled || diagnostic.errorType == NetworkErrorType::Canceled)
        return QStringLiteral("cancelled");
    if (diagnostic.errorType == NetworkErrorType::Offline)
        return QStringLiteral("offline_cache_miss");
    if (diagnostic.errorType == NetworkErrorType::Timeout) {
        if (retryable)
            *retryable = true;
        return QStringLiteral("timeout");
    }
    if (diagnostic.statusCode == 404 || diagnostic.errorType == NetworkErrorType::NotFound)
        return QStringLiteral("http_not_found");
    if (diagnostic.statusCode == 429 || diagnostic.errorType == NetworkErrorType::RateLimited) {
        if (retryable)
            *retryable = true;
        return QStringLiteral("http_rate_limited");
    }
    if (RetryPolicy().retryableStatusCodes.contains(diagnostic.statusCode)) {
        if (retryable)
            *retryable = true;
        return QStringLiteral("http_server_error");
    }
    return QStringLiteral("export_failed");
}

/**
 * @brief 从旧版纯文本错误中识别下载故障。
 * @param message 旧版诊断文本。
 * @param retryable 接收是否可以重试。
 * @return 稳定原因码。
 */
QString CliMachine::downloadReason(const QString& message, bool* retryable) {
    if (retryable)
        *retryable = false;
    static const QRegularExpression httpStatus(QStringLiteral("\\bHTTP\\s+(\\d{3})\\b"),
                                               QRegularExpression::CaseInsensitiveOption);  ///< HTTP 状态码匹配规则。
    const QRegularExpressionMatch match = httpStatus.match(message);  ///< 当前诊断中的状态码。
    if (match.hasMatch()) {
        const int status = match.captured(1).toInt();  ///< 服务端返回的 HTTP 状态码。
        if (status == 404)
            return QStringLiteral("http_not_found");
        if (RetryPolicy().retryableStatusCodes.contains(status)) {
            if (retryable)
                *retryable = true;
            return status == 429 ? QStringLiteral("http_rate_limited") : QStringLiteral("http_server_error");
        }
        return QStringLiteral("export_failed");
    }
    if (message.contains(QStringLiteral("timeout"), Qt::CaseInsensitive) ||
        message.contains(QStringLiteral("timed out"), Qt::CaseInsensitive) ||
        message.contains(QStringLiteral("time limit"), Qt::CaseInsensitive)) {
        if (retryable)
            *retryable = true;
        return QStringLiteral("timeout");
    }
    return QStringLiteral("export_failed");
}

/**
 * @brief 汇总任务的全部输入文件路径，跳过标准输入标记。
 * @param parser 已解析的命令行参数。
 * @return 输入文件路径列表（库转换模式包含全部 -i 文件）。
 */
static QStringList taskInputFiles(const CommandLineParser& parser) {
    QStringList inputs;  ///< 本次任务的输入文件路径。
    const QStringList multi = parser.inputFiles();  ///< 库转换模式的多输入文件。
    for (const QString& path : multi) {  // 当前多输入文件路径。
        if (!path.isEmpty() && path != QStringLiteral("-") && !inputs.contains(path))
            inputs.append(path);
    }
    const QString single = parser.inputFile();  ///< 单输入模式的输入文件。
    if (!single.isEmpty() && single != QStringLiteral("-") && !inputs.contains(single))
        inputs.append(single);
    return inputs;
}

/**
 * @brief 检查输出文件、目录与输入库目录树是否重叠。
 * @param input 用户选择的源路径。
 * @param target 已解析父目录别名的实际输出路径。
 * @param directory 输出是否会替换整个目录。
 */
static bool overlapsLibraryInput(const QString& input, const QString& target, bool directory) {
#ifdef Q_OS_LINUX
    constexpr auto sensitivity = Qt::CaseSensitive;  ///< Linux 路径保持大小写。
#else
    constexpr auto sensitivity = Qt::CaseInsensitive;  ///< 默认大小写折叠的目标平台。
#endif
    const QString source = resolvedPath(input);  ///< 输入实体位置。
    if (source.isEmpty() || target.isEmpty())
        return true;
    const auto contains = [&](const QString& root, const QString& child) {  // 必须匹配完整路径分量。
        return child.startsWith(root.endsWith('/') ? root : root + "/", sensitivity);
    };
    return source.compare(target, sensitivity) == 0 || (QFileInfo(input).isDir() && contains(source, target)) ||
           (directory && contains(target, source));
}

/**
 * @brief 检查报告路径，禁止与导出结果或输入文件冲突。
 * @param parser 当前命令行参数。
 * @return 路径不安全时的错误说明。
 */
QString CliMachine::reportPathError(const CommandLineParser& parser) {
    QString error;  ///< 路径检查错误。
    if (!parser.jsonReportPath().isEmpty()) {
        const QString report = resolvedPath(parser.jsonReportPath());  ///< 报告目标的实际路径。
        const QString target = resolvedPath(parser.outputDir());  ///< 导出目录的实际路径。
#ifdef Q_OS_WIN
        constexpr Qt::CaseSensitivity pathCase = Qt::CaseInsensitive;  ///< Windows 路径比较规则。
#else
        constexpr Qt::CaseSensitivity pathCase = Qt::CaseSensitive;  ///< 路径比较规则。
#endif
        const QString prefix = target.endsWith(QLatin1Char('/')) ? target : target + QLatin1Char('/');  ///< 目录前缀。
        QString inputConflict;  ///< 与报告冲突的输入文件。
        for (const QString& input : taskInputFiles(parser)) {  // 逐一核对全部输入文件。
            if (report.compare(resolvedPath(input), pathCase) == 0 ||
                (parser.cliMode() == CommandLineParser::CliMode::ConvertLibrary &&
                 overlapsLibraryInput(input, report, false))) {
                inputConflict = input;
                break;
            }
        }
        if (QFileInfo(parser.jsonReportPath()).isSymLink())
            error = QStringLiteral("JSON 报告路径不能是符号链接: %1").arg(parser.jsonReportPath());
        else if (report.compare(target, pathCase) == 0 || report.startsWith(prefix, pathCase))
            error = QStringLiteral("JSON 报告不能位于导出目录内: %1").arg(report);
        else if (!inputConflict.isEmpty())
            error = QStringLiteral("JSON 报告不能覆盖输入文件: %1").arg(inputConflict);
        else if (!parser.overwriteExistingFiles() && QFileInfo::exists(report))
            error = QStringLiteral("JSON 报告已存在且禁止覆盖: %1").arg(report);
        else {
            const QFileInfo reportInfo(parser.jsonReportPath());  ///< 报告目标的文件状态。
            const QFileInfo reportParent(reportInfo.absolutePath());  ///< 报告文件的父目录。
            if (reportInfo.exists() && !reportInfo.isFile())
                error = QStringLiteral("JSON 报告路径不是普通文件: %1").arg(report);
            else if (!reportParent.isDir() || !reportParent.isWritable())
                error = QStringLiteral("JSON 报告父目录不存在或不可写: %1").arg(reportParent.absoluteFilePath());
        }
    }

    return error;
}

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
static constexpr auto logPathCase = Qt::CaseInsensitive;  ///< 在默认不区分大小写的平台保守检查别名。
#else
static constexpr auto logPathCase = Qt::CaseSensitive;  ///< 区分大小写的路径比较规则。
#endif

/**
 * @brief 计算默认错误文件路径，不在预检期间创建目录。
 * @return 默认文件路径，无法确定应用数据目录时为空。
 */
QString CliMachine::defaultErrorLogPath() {
    // 应用本地数据目录。
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return appData.isEmpty() ? QString() : QDir(appData).filePath(QStringLiteral("logs/error.log"));
}

/**
 * @brief 比较日志实际路径，合并经目录别名指向同一文件的输出。
 * @param path 待判断的普通日志路径。
 * @return 与默认日志路径一致时返回 true。
 */
bool CliMachine::sharesErrorLog(const QString& path) {
    const QString target = defaultErrorLogPath();  ///< 默认错误日志的物理路径入口。
    if (target.isEmpty() || path.isEmpty())
        return false;
    const QString log = resolvedPath(path);  ///< 显式文件的规范化路径。
    return !log.isEmpty() && log.compare(resolvedPath(target), logPathCase) == 0;
}

/**
 * @brief 判断日志文件、锁及滚动备份是否占用任务路径或其祖先、后代。
 * @param log 已解析的日志文件路径。
 * @param resource 已解析的任务路径。
 * @param shared 是否使用跨进程锁。
 * @return 存在路径冲突时返回 true。
 */
static bool logOverlaps(const QString& log, const QString& resource, bool shared) {
    // parent 为待检查的祖先，child 为可能被占用的文件或子目录。
    const auto contains = [](const QString& parent, const QString& child) {
        return child.compare(parent, logPathCase) == 0 ||
               child.startsWith(parent.endsWith('/') ? parent : parent + '/', logPathCase);
    };
    if (contains(resource, log) || contains(log, resource))
        return true;
    if (shared && contains(log + QStringLiteral(".lock"), resource))
        return true;
    const QFileInfo file(log);  ///< 滚动文件与当前文件共用的名称和目录信息。
    const QString directory = file.absolutePath();  ///< 滚动备份所在目录。
    if (!contains(directory, resource))
        return false;
    const QString suffix = file.completeSuffix();  ///< 包含多段扩展名的日志后缀。
    const QRegularExpression history(QStringLiteral("\\A%1_\\d{8}_\\d{6}_\\d+%2(?:/|\\z)")
                                         .arg(QRegularExpression::escape(file.baseName()),
                                              suffix.isEmpty() ? QString() : QRegularExpression::escape('.' + suffix)),
                                     logPathCase == Qt::CaseInsensitive ? QRegularExpression::CaseInsensitiveOption
                                                                        : QRegularExpression::NoPatternOption);
    ///< 与 FileAppender::cleanupOldFiles 的历史文件规则一致。
    return history.match(resource.mid(directory.size() + (directory.endsWith('/') ? 0 : 1))).hasMatch();
}

/**
 * @brief 在打开文件日志之前排除输入、报告和所有潜在导出路径。
 * @param parser 已解析的命令行参数。
 * @param logPath 待检查的日志文件路径。
 * @return 存在冲突时返回诊断，否则返回空字符串。
 */
QString CliMachine::logPathError(const CommandLineParser& parser, const QString& logPath) {
    if (logPath.isEmpty())
        return {};
    // 已存在的目录无法作为日志文件打开，交由日志初始化保留原有错误码。
    if (QFileInfo(logPath).isDir())
        return {};
    const QString log = resolvedPath(logPath);  ///< 解析符号链接后的日志路径。
    if (log.isEmpty())
        return QStringLiteral("无法解析日志路径: %1").arg(logPath);
    const bool shared = sharesErrorLog(logPath);  ///< 是否使用默认日志的锁与滚动策略。
    const QString defaultLog = defaultErrorLogPath();  ///< 需要保护的默认日志文件。
    if (!shared && !defaultLog.isEmpty()) {
        const QString target = resolvedPath(defaultLog);  ///< 解析目录别名后的默认日志。
        if (!target.isEmpty() && (logOverlaps(target, log, true) || logOverlaps(log, target, false)))
            return QStringLiteral("显式日志与默认错误日志路径冲突: %1").arg(logPath);
    }
    if (shared && QFileInfo(log + QStringLiteral(".lock")).isSymLink())
        return QStringLiteral("日志锁文件不能是符号链接: %1").arg(logPath);
    const QString configPath = selectedConfigPath(parser);  ///< 本次任务选择的配置文件。
    QStringList resources{parser.outputDir(),
                          parser.jsonReportPath(),
                          configPath,
                          ConfigService::defaultConfigPath(),
                          ConfigService::defaultCacheDir()};  ///< 初始化或导出期间可能访问的资源。
    for (const QString& input : taskInputFiles(parser))  // 全部输入文件都受日志路径保护。
        resources.append(input);
    QString configuredCache = ConfigService::defaultCacheDir();  ///< 配置文件或默认值指定的缓存目录。
    if (parser.isCacheDirSet()) {
        configuredCache = QDir::cleanPath(parser.cacheDir());
    } else {
        QFile configFile(configPath);  ///< 只读获取实际生效的缓存配置。
        if (QFileInfo(configPath).isFile() && configFile.open(QIODevice::ReadOnly)) {
            QJsonParseError parseError;  ///< 只读配置解析结果。
            // 配置文件中已有的缓存设置。
            const QJsonDocument document = QJsonDocument::fromJson(configFile.readAll(), &parseError);
            if (parseError.error == QJsonParseError::NoError)
                configuredCache = document.object().value(QStringLiteral("cacheDir")).toString(configuredCache);
        }
    }
    resources.append(configuredCache);
    // 文件自身为链接时，滚动操作仍使用链接所在目录和原始文件名。
    const QFileInfo original(logPath);  ///< 日志入口的路径信息。
    // 保留末级链接名称的日志路径。
    const QString entry = QDir(resolvedPath(original.absolutePath())).filePath(original.fileName());
    // path：当前检查的输入、配置、报告、缓存或导出目标。
    for (const QString& path : resources) {
        if (path.isEmpty())
            continue;
        const QString resource = resolvedPath(path);  ///< 已解析现有祖先的任务路径。
        const QFileInfo info(path);  ///< 同时保护符号链接自身，避免滚动清理删除任务入口。
        const QString alias =
            info.isSymLink() ? QDir(resolvedPath(info.absolutePath())).filePath(info.fileName()) : resource;
        ///< 保留末级链接的任务路径。
        // target：任务使用的物理路径或原始入口。
        const auto overlaps = [&](const QString& target) {
            return logOverlaps(log, target, shared) || (entry != log && logOverlaps(entry, target, shared));
        };
        if (resource.isEmpty() || overlaps(resource) || (alias != resource && overlaps(alias)))
            return QStringLiteral("日志文件或辅助文件与任务路径冲突: %1 (%2)").arg(logPath, path);
    }
    QStringList files{logPath};  ///< 可能由日志系统打开或删除的现有文件。
    if (shared)
        files.append(log + QStringLiteral(".lock"));
    // filePath：日志文件或跨进程锁文件。
    for (const QString& filePath : files) {
        if (!QFileInfo(filePath).isFile())
            continue;
        std::error_code error;  ///< 检查现有文件硬链接数量时的错误。
#ifdef Q_OS_WIN
        const std::filesystem::path nativePath(filePath.toStdWString());  ///< Windows 原生 Unicode 路径。
#else
        const std::filesystem::path nativePath(QFile::encodeName(filePath).constData());  ///< 本地编码路径。
#endif
        const auto links = std::filesystem::hard_link_count(nativePath, error);  ///< 目标文件的硬链接数量。
        if (error)
            return QStringLiteral("无法检查日志文件硬链接: %1 (%2)")
                .arg(filePath, QString::fromStdString(error.message()));
        if (links > 1)
            return QStringLiteral("日志文件不能是存在多个硬链接的文件: %1").arg(filePath);
    }
    return {};
}

/**
 * @brief 检查输入和目标路径而不创建配置、缓存或导出文件。
 * @param parser 已解析参数。
 * @param version 程序版本。
 * @param error 接收错误说明。
 * @param logPath 包括自动调试日志在内的实际普通日志路径。
 * @return 预检计划；失败时返回版本化错误对象。
 */
QJsonObject CliMachine::preflight(const CommandLineParser& parser,
                                  const QString& version,
                                  QString& error,
                                  const QString& logPath,
                                  QSharedPointer<const LibraryConversionPlan>* snapshot) {
    if (snapshot)
        snapshot->clear();

    const QString configPath = selectedConfigPath(parser);  ///< 本次启动将读取的配置路径。
    const QFileInfo configInfo(configPath);  ///< 读取前检查配置目标的文件类型。
    if (configInfo.exists() && !configInfo.isFile()) {
        error = QStringLiteral("配置路径不是普通文件: %1").arg(configPath);
        return CliMachine::error(version, QStringLiteral("preflight_failed"), error);
    }
    error = logPathError(parser, logPath.isEmpty() ? parser.logFile() : logPath);
    if (!error.isEmpty())
        return CliMachine::error(version, QStringLiteral("preflight_failed"), error);
    QStringList ids;  ///< 待处理的规范化元器件编号。
    QJsonArray invalid;  ///< 无效输入及其行号。
    QJsonArray duplicates;  ///< 重复输入及其行号。
    int received = 0;  ///< 非空输入记录数量。
    bool completeCounts = true;  ///< 是否能够统计全部原始记录。
    QJsonObject bomDiagnostics;  ///< BOM 编号单元格诊断。
    if (parser.cliMode() == CommandLineParser::CliMode::ConvertComponent) {
        const QString id = parser.componentId().trimmed().toUpper();  ///< 规范化单个编号。
        if (!BomParser::validateId(id)) {
            error = QStringLiteral("元器件编号无效: %1").arg(id);
            invalid.append(QJsonObject{{QStringLiteral("value"), id}});
        } else
            ids.append(id);
        received = 1;
    } else if (parser.cliMode() == CommandLineParser::CliMode::ConvertBom) {
        ids = FileReader::readBomFile(parser.inputFile(), error, &bomDiagnostics);
        received = bomDiagnostics.value(QStringLiteral("received_count")).toInt();
        invalid = bomDiagnostics.value(QStringLiteral("invalid")).toArray();
        duplicates = bomDiagnostics.value(QStringLiteral("duplicates")).toArray();
        completeCounts = bomDiagnostics.value(QStringLiteral("counts_complete")).toBool();
    } else if (parser.cliMode() == CommandLineParser::CliMode::ConvertBatch) {
        QFile file;  ///< 列表文件或标准输入。
        if (parser.inputFile() == QStringLiteral("-")) {
            if (!file.open(stdin, QIODevice::ReadOnly))
                error = QStringLiteral("无法读取标准输入");
        } else {
            file.setFileName(parser.inputFile());
            if (!file.open(QIODevice::ReadOnly))
                error = QStringLiteral("无法打开输入文件: %1").arg(parser.inputFile());
        }
        if (error.isEmpty()) {
            QTextStream stream(&file);  ///< UTF-8 输入流。
            stream.setEncoding(QStringConverter::Utf8);
            QSet<QString> seenInput;  ///< 已接受的规范化编号。
            int lineNumber = 0;  ///< 当前物理行号。
            while (!stream.atEnd()) {
                const QString value = stream.readLine().trimmed();  ///< 当前输入记录。
                ++lineNumber;
                if (value.isEmpty())
                    continue;
                ++received;
                const QString id = value.toUpper();  ///< 规范化编号。
                if (!BomParser::validateId(value))
                    invalid.append(QJsonObject{{QStringLiteral("value"), value}, {QStringLiteral("line"), lineNumber}});
                else if (seenInput.contains(id))
                    duplicates.append(
                        QJsonObject{{QStringLiteral("value"), value}, {QStringLiteral("line"), lineNumber}});
                else {
                    ids.append(id);
                    seenInput.insert(id);
                }
            }
        }
    } else if (parser.cliMode() == CommandLineParser::CliMode::ConvertLibrary) {
        QSet<QString> seenFiles;  ///< 已接受的输入文件路径。
        for (const QString& rawPath : parser.inputFiles()) {  // 当前输入文件路径。
            const QString path = rawPath.trimmed();  ///< 去除首尾空白后的路径。
            if (path.isEmpty())
                continue;
            ++received;
            const QFileInfo info(path);  ///< 输入文件状态。
            // 库转换允许普通文件或 .pretty 封装库目录。
            const bool isPrettyDir =
                info.isDir() && info.suffix().compare(QStringLiteral("pretty"), Qt::CaseInsensitive) == 0;
            if (!info.exists() || (!info.isFile() && !isPrettyDir)) {
                invalid.append(QJsonObject{{QStringLiteral("value"), path}});
                continue;
            }
            const QString absolutePath = info.absoluteFilePath();  ///< 规范化绝对路径。
            if (seenFiles.contains(absolutePath)) {
                duplicates.append(QJsonObject{{QStringLiteral("value"), path}});
                continue;
            }
            seenFiles.insert(absolutePath);
            ids.append(absolutePath);
        }
    } else {
        error = QStringLiteral("无效的转换子命令");
    }
    QSet<QString> seen;  ///< 已加入计划的编号。
    QStringList normalized;  ///< 去重并保持原始顺序的编号。
    for (const QString& id : ids) {
        if (parser.cliMode() == CommandLineParser::CliMode::ConvertLibrary) {
            // 库转换的输入是文件路径，不做 LCSC 编号规范化。
            if (!seen.contains(id)) {
                normalized.append(id);
                seen.insert(id);
            }
            continue;
        }
        const QString value = id.trimmed().toUpper();  ///< 当前规范化编号。
        if (!seen.contains(value)) {
            normalized.append(value);
            seen.insert(value);
        }
    }
    if (error.isEmpty() && normalized.isEmpty()) {
        error = parser.cliMode() == CommandLineParser::CliMode::ConvertLibrary
                    ? QStringLiteral("输入中没有有效的库文件")
                    : QStringLiteral("输入中没有有效的元器件编号");
    }
    if (error.isEmpty() && parser.strictInput() && !invalid.isEmpty())
        error = parser.cliMode() == CommandLineParser::CliMode::ConvertLibrary
                    ? QStringLiteral("严格输入模式不允许无效库文件")
                    : QStringLiteral("严格输入模式不允许无效编号");
    const QJsonObject inputDiagnostics{
        {QStringLiteral("unit"),
         parser.cliMode() == CommandLineParser::CliMode::ConvertLibrary ? QStringLiteral("input_files")
         : bomDiagnostics.isEmpty()                                     ? QStringLiteral("non_empty_records")
                                                                        : QStringLiteral("candidate_cells")},
        {QStringLiteral("received_count"), received},
        {QStringLiteral("accepted_count"), normalized.size()},
        {QStringLiteral("invalid_count"), invalid.size()},
        {QStringLiteral("duplicate_count"), duplicates.size()},
        {QStringLiteral("counts_complete"), completeCounts},
        {QStringLiteral("invalid"), invalid},
        {QStringLiteral("duplicates"), duplicates}};  ///< 输入诊断汇总。

    const QString output = QFileInfo(parser.outputDir()).absoluteFilePath();  ///< 输出目录的绝对路径。
    QFileInfo outputInfo(output);  ///< 输出目录的现有状态。
    if (error.isEmpty() && outputInfo.exists() && !outputInfo.isDir())
        error = QStringLiteral("输出路径不是目录: %1").arg(output);
    QFileInfo ancestor = outputInfo;  ///< 用于检查写入权限的最近存在的父路径。
    while (!ancestor.exists()) {
        const QString parent = ancestor.dir().absolutePath();  ///< 当前路径的父目录。
        if (parent == ancestor.absoluteFilePath())
            break;
        ancestor.setFile(parent);
    }
    if (error.isEmpty() && (!ancestor.isDir() || !ancestor.isWritable()))
        error = QStringLiteral("输出目录不可写: %1").arg(output);

    if (error.isEmpty())
        error = reportPathError(parser);

    TargetCapability capability;  ///< 所选目标的能力定义。
    if (!findTargetCapability(parser.targetFormat(), &capability) && error.isEmpty())
        error = QStringLiteral("未知的导出目标: %1").arg(parser.targetFormat());
    const bool libraryMode =
        parser.cliMode() == CommandLineParser::CliMode::ConvertLibrary;  ///< 本地库需要按文件内容推导产物。
    auto options = CliContext::optionsFor(parser);  ///< 与正式执行相同的写入模式和目标。
    QSharedPointer<LibraryConversionPlan> library;  ///< 模型字节只加载一次。
    if (error.isEmpty() && libraryMode) {
        library = QSharedPointer<LibraryConversionPlan>::create(normalized, options, parser.exportTimeoutSeconds());
        options = library->options;
        // 全部解析失败的实际调用仍由转换器输出 import_failed 和退出码 4。
        if (library->tasks.isEmpty() && (parser.dryRun() || library->inputs.hasSuccessfulImport()))
            error = QStringLiteral("没有可执行的库转换条目");
        if (parser.strictInput() && library->failedInputs)
            error = QStringLiteral("严格模式下存在无效库文件");
        for (const auto& fp : std::as_const(library->tasks.footprintIrs)) {  // 预检和实际阶段使用相同的制造限制。
            const auto conflict = localFootprintConflict(fp, options.targetFormat);  ///< 目标无法保留的制造数据。
            if (!conflict.isEmpty() && library->tasks.footprintIrs.size() == 1 && !options.exportSymbol)
                error = conflict;
        }
    }
    const QString libName = PathSecurity::sanitizeFilename(parser.libName());  ///< 安全库名称。
    QJsonArray paths;  ///< 可在预检阶段确定的库路径。
    const auto checkPath = [&](const QString& type, const QString& extension, bool directory) {
        const QString path = QDir(output).filePath(libName + extension);  ///< 当前库文件或目录路径。
        const QFileInfo info(path);  ///< 目标库的文件系统状态。
        const bool exists = info.exists();  ///< 目标库是否已经存在。
        for (const auto& entry : std::as_const(paths)) {  // 组合库符号与封装共用一个物理路径。
            if (entry.toObject().value("path").toString() == path)
                return;
        }
        if (libraryMode) {
            const QString destination = resolvedPath(path);  ///< 保护目录输入及单独选择的封装。
            for (const auto& input : std::as_const(normalized)) {
                if (overlapsLibraryInput(input, destination, directory)) {
                    error = QStringLiteral("目标库与输入重叠：%1 (%2)").arg(path, input);
                    return;
                }
            }
        }
        if (libraryMode && (info.isSymLink() || info.isJunction()))
            error = QStringLiteral("本地库输出路径不能是链接：%1").arg(path);
        paths.append(
            QJsonObject{{QStringLiteral("type"), type},
                        {QStringLiteral("path"), path},
                        {QStringLiteral("exists"), exists},
                        {QStringLiteral("kind"), directory ? QStringLiteral("directory") : QStringLiteral("file")}});
        if (error.isEmpty() && exists && (directory ? !info.isDir() : !info.isFile()))
            error = QStringLiteral("目标库路径类型不匹配: %1").arg(path);
        if (error.isEmpty() && exists && !parser.overwriteExistingFiles() &&
            !capability.writeModes.contains(QStringLiteral("append")))
            error = QStringLiteral("目标库已存在且不支持追加: %1").arg(path);
    };
    if (error.isEmpty() && options.exportSymbol) {
        const auto exporter = ExporterFactory::createSymbolExporter(capability.format);  ///< 符号导出器描述。
        if (exporter) {
            checkPath(QStringLiteral("symbol"), exporter->libraryFileExtension(), exporter->isDirectoryOutput());
            if (error.isEmpty() && capability.format == TargetEdaFormat::Pads)
                checkPath(QStringLiteral("symbol_companion"), QStringLiteral("_PADS.p"), false);
        }
    }
    if (error.isEmpty() && options.exportFootprint && capability.footprint) {
        const auto exporter = ExporterFactory::createFootprintExporter(capability.format);  ///< 封装导出器描述。
        if (exporter)
            checkPath(QStringLiteral("footprint"), exporter->libraryFileExtension(), exporter->isDirectoryOutput());
    }
    if (!error.isEmpty()) {
        QJsonObject result = CliMachine::error(version, QStringLiteral("preflight_failed"), error);  ///< 预检失败结果。
        result.insert(QStringLiteral("input_diagnostics"), inputDiagnostics);
        return result;
    }
    QJsonArray outputs;  ///< 本次选择的导出产物。
    if (options.exportSymbol)
        outputs.append(QStringLiteral("symbol"));
    if (options.exportFootprint && capability.footprint)
        outputs.append(QStringLiteral("footprint"));
    if (options.exportModel3D)
        outputs.append(QStringLiteral("3d"));
    if (!libraryMode && parser.exportPreview())
        outputs.append(QStringLiteral("preview"));
    if (!libraryMode && parser.exportDatasheet())
        outputs.append(QStringLiteral("datasheet"));
    QJsonObject result{{QStringLiteral("schema_version"), 1},
                       {QStringLiteral("program_version"), version},
                       {QStringLiteral("status"), QStringLiteral("planned")},
                       {QStringLiteral("target"), capability.id},
                       {QStringLiteral("component_ids"), QJsonArray::fromStringList(normalized)},
                       {QStringLiteral("input_diagnostics"), inputDiagnostics},
                       {QStringLiteral("outputs"), outputs},
                       {QStringLiteral("required_outputs"), QJsonArray::fromStringList(parser.requiredOutputs())},
                       {QStringLiteral("model_format"),
                        options.exportModel3D ? QJsonValue(options.needsModel3DStep()
                                                               ? (options.needsModel3DWrl() ? QStringLiteral("both")
                                                                                            : QStringLiteral("step"))
                                                               : QStringLiteral("wrl"))
                                              : QJsonValue(QJsonValue::Null)},
                       {QStringLiteral("overwrite_existing"), parser.overwriteExistingFiles()},
                       {QStringLiteral("update_mode"), parser.updateMode()},
                       {QStringLiteral("output_directory"), output},
                       {QStringLiteral("known_paths"), paths},
                       {QStringLiteral("upstream_metadata"), QStringLiteral("not_checked")}};  ///< 预检计划结果。
    if (library) {
        result.insert("input_files", QJsonArray::fromStringList(normalized));
        result.insert("input_file_count", normalized.size());
        result.insert("expanded_file_count", library->inputs.files.size());
        result.insert("failed_input_file_count", library->failedInputs + invalid.size());
        result.insert("imported_count", library->tasks.metadataEntries.size());
        result.insert("component_count", library->tasks.componentIrs.size());
        result.insert("symbol_count", library->inputs.symbols.size());
        result.insert("footprint_count", library->inputs.footprints.size());
        result.insert("model_count", library->modelCount);
        QJsonArray messages;  ///< 库解析警告及部分失败的原始原因。
        for (const auto& diagnostic : library->inputs.diagnostics.items())
            messages.append(diagnostic.filePath + ": " + diagnostic.message);
        result.insert("diagnostics", messages);
        QJsonArray renames;  ///< 实际批次名称映射。
        for (const auto& rename : library->renames)
            renames.append(QJsonObject{{"task_id", rename.taskId},
                                       {"original_name", rename.originalName},
                                       {"target_name", rename.targetName}});
        result.insert("renames", renames);
        if (snapshot)
            *snapshot = library;
    }
    return result;
}

}  // namespace EasyKiConverter
