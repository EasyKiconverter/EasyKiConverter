#include "CliMachine.h"

#include "FileReader.h"
#include "core/ExporterFactory.h"
#include "core/network/INetworkClient.h"
#include "services/BomParser.h"
#include "services/ConfigService.h"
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
    const bool hasMetadata = knownTarget && report.value(QStringLiteral("write_mode")).isString() &&
                             report.value(QStringLiteral("output_dir")).isString();  ///< 是否具有目标与路径信息。
    const bool incremental =
        knownTarget && capability.writeModes.contains(QStringLiteral("append"));  ///< 是否支持追加。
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
        return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("easykiconverter_config.json"));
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
        outputs.append(QStringLiteral("3d"));
        outputs.append(QStringLiteral("preview"));
        outputs.append(QStringLiteral("datasheet"));
        targets.append(
            QJsonObject{{QStringLiteral("id"), capability.id},
                        {QStringLiteral("availability"),
                         capability.publiclyVisible ? QStringLiteral("public") : QStringLiteral("experimental")},
                        {QStringLiteral("outputs"), outputs},
                        {QStringLiteral("model_formats"), QJsonArray::fromStringList(capability.modelFormats)},
                        {QStringLiteral("write_modes"), QJsonArray::fromStringList(capability.writeModes)},
                        {QStringLiteral("model_in_footprint"), capability.embeddedModel}});
    }
    return {{QStringLiteral("schema_version"), 1},
            {QStringLiteral("program_version"), version},
            {QStringLiteral("commands"),
             QJsonArray{QStringLiteral("component"), QStringLiteral("bom"), QStringLiteral("batch")}},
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
        if (QFileInfo(parser.jsonReportPath()).isSymLink())
            error = QStringLiteral("JSON 报告路径不能是符号链接: %1").arg(parser.jsonReportPath());
        else if (report.compare(target, pathCase) == 0 || report.startsWith(prefix, pathCase))
            error = QStringLiteral("JSON 报告不能位于导出目录内: %1").arg(report);
        else if (!parser.inputFile().isEmpty() && report.compare(resolvedPath(parser.inputFile()), pathCase) == 0)
            error = QStringLiteral("JSON 报告不能覆盖输入文件: %1").arg(report);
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
    const QString output = resolvedPath(parser.outputDir());  ///< 解析后的导出目录。
    if (log.isEmpty() || output.isEmpty())
        return QStringLiteral("无法解析日志或导出路径: %1").arg(logPath);
#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity pathCase = Qt::CaseInsensitive;  ///< Windows 路径比较规则。
#else
    constexpr Qt::CaseSensitivity pathCase = Qt::CaseSensitive;  ///< 当前平台路径比较规则。
#endif
    const QString prefix = output.endsWith(QLatin1Char('/')) ? output : output + QLatin1Char('/');
    ///< 包含目录分隔符的导出目录前缀。
    const QString logPrefix = log.endsWith(QLatin1Char('/')) ? log : log + QLatin1Char('/');
    ///< 将日志路径视为目录时的边界前缀。
    if (log.compare(output, pathCase) == 0 || log.startsWith(prefix, pathCase) ||
        output.startsWith(logPrefix, pathCase))
        return QStringLiteral("日志文件不能与导出目录重叠: %1").arg(logPath);
    if (!parser.inputFile().isEmpty() && parser.inputFile() != QStringLiteral("-") &&
        log.compare(resolvedPath(parser.inputFile()), pathCase) == 0)
        return QStringLiteral("日志文件不能覆盖输入文件: %1").arg(logPath);
    if (!parser.jsonReportPath().isEmpty() && log.compare(resolvedPath(parser.jsonReportPath()), pathCase) == 0)
        return QStringLiteral("日志文件不能覆盖 JSON 报告: %1").arg(logPath);
    const QString defaultConfig = ConfigService::defaultConfigPath();  ///< 配置服务使用的默认配置文件。
    const QString configPath = selectedConfigPath(parser);  ///< 本次任务选择的配置文件。
    if (log.compare(resolvedPath(configPath), pathCase) == 0 || log.compare(resolvedPath(defaultConfig), pathCase) == 0)
        return QStringLiteral("日志文件不能覆盖配置文件: %1").arg(logPath);

    QString configuredCache = ConfigService::defaultCacheDir();  ///< 配置文件或默认值指定的缓存目录。
    if (parser.isCacheDirSet()) {
        configuredCache = QDir::cleanPath(parser.cacheDir());
    } else {
        QFile configFile(configPath);  ///< 只读获取实际生效的缓存配置。
        if (configFile.open(QIODevice::ReadOnly)) {
            QJsonParseError parseError;  ///< 只读配置解析结果。
            const QJsonDocument document = QJsonDocument::fromJson(configFile.readAll(), &parseError);
            ///< 配置文件中已有的缓存设置。
            if (parseError.error == QJsonParseError::NoError)
                configuredCache = document.object().value(QStringLiteral("cacheDir")).toString(configuredCache);
        }
    }
    // 服务初始化会先访问默认缓存；目标缓存设置失败时也可能继续使用默认缓存。
    const QStringList cachePaths{ConfigService::defaultCacheDir(), configuredCache};  ///< 可能使用的缓存目录。
    // cachePath：当前检查的缓存目录。
    for (const QString& cachePath : cachePaths) {
        if (cachePath.isEmpty())
            continue;
        const QString cache = resolvedPath(cachePath);  ///< 解析后的缓存目录。
        if (cache.isEmpty())
            return QStringLiteral("无法解析缓存目录: %1").arg(cachePath);
        const QString cachePrefix = cache.endsWith(QLatin1Char('/')) ? cache : cache + QLatin1Char('/');
        ///< 包含目录分隔符的缓存目录前缀。
        if (log.compare(cache, pathCase) == 0 || log.startsWith(cachePrefix, pathCase) ||
            cache.startsWith(logPrefix, pathCase))
            return QStringLiteral("日志文件不能与缓存目录重叠: %1").arg(logPath);
    }
    if (QFileInfo(logPath).isFile()) {
        std::error_code error;  ///< 检查现有文件硬链接数量时的错误。
#ifdef Q_OS_WIN
        const std::filesystem::path nativePath(logPath.toStdWString());  ///< Windows 原生 Unicode 路径。
#else
        const std::filesystem::path nativePath(QFile::encodeName(logPath).constData());  ///< 本地编码路径。
#endif
        const auto links = std::filesystem::hard_link_count(nativePath, error);  ///< 目标文件的硬链接数量。
        if (error)
            return QStringLiteral("无法检查日志文件硬链接: %1 (%2)")
                .arg(logPath, QString::fromStdString(error.message()));
        if (links > 1)
            return QStringLiteral("日志文件不能是存在多个硬链接的文件: %1").arg(logPath);
    }
    return {};
}

/**
 * @brief 检查输入和目标路径而不创建配置、缓存或导出文件。
 * @param parser 已解析参数。
 * @param version 程序版本。
 * @param error 接收错误说明。
 * @return 预检计划；失败时返回版本化错误对象。
 */
QJsonObject CliMachine::preflight(const CommandLineParser& parser, const QString& version, QString& error) {
    const QString configPath = selectedConfigPath(parser);  ///< 本次启动将读取的配置路径。
    const QFileInfo configInfo(configPath);  ///< 读取前检查配置目标的文件类型。
    if (configInfo.exists() && !configInfo.isFile()) {
        error = QStringLiteral("配置路径不是普通文件: %1").arg(configPath);
        return CliMachine::error(version, QStringLiteral("preflight_failed"), error);
    }
    error = logPathError(parser, parser.logFile());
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
    } else {
        error = QStringLiteral("无效的转换子命令");
    }
    QSet<QString> seen;  ///< 已加入计划的编号。
    QStringList normalized;  ///< 去重并保持原始顺序的编号。
    for (const QString& id : ids) {
        const QString value = id.trimmed().toUpper();  ///< 当前规范化编号。
        if (!seen.contains(value)) {
            normalized.append(value);
            seen.insert(value);
        }
    }
    if (error.isEmpty() && normalized.isEmpty())
        error = QStringLiteral("输入中没有有效的元器件编号");
    if (error.isEmpty() && parser.strictInput() && !invalid.isEmpty())
        error = QStringLiteral("严格输入模式不允许无效编号");
    const QJsonObject inputDiagnostics{
        {QStringLiteral("unit"),
         bomDiagnostics.isEmpty() ? QStringLiteral("non_empty_records") : QStringLiteral("candidate_cells")},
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
    const QString libName = PathSecurity::sanitizeFilename(parser.libName());  ///< 安全库名称。
    QJsonArray paths;  ///< 可在预检阶段确定的库路径。
    const auto checkPath = [&](const QString& type, const QString& extension, bool directory) {
        const QString path = QDir(output).filePath(libName + extension);  ///< 当前库文件或目录路径。
        const QFileInfo info(path);  ///< 目标库的文件系统状态。
        const bool exists = info.exists();  ///< 目标库是否已经存在。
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
    if (error.isEmpty() && parser.exportSymbol()) {
        const auto exporter = ExporterFactory::createSymbolExporter(capability.format);  ///< 符号导出器描述。
        if (exporter) {
            checkPath(QStringLiteral("symbol"), exporter->libraryFileExtension(), exporter->isDirectoryOutput());
            if (error.isEmpty() && capability.format == TargetEdaFormat::Pads)
                checkPath(QStringLiteral("symbol_companion"), QStringLiteral("_PADS.p"), false);
        }
    }
    if (error.isEmpty() && parser.exportFootprint() && capability.footprint) {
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
    if (parser.exportSymbol())
        outputs.append(QStringLiteral("symbol"));
    if (parser.exportFootprint() && capability.footprint)
        outputs.append(QStringLiteral("footprint"));
    if (parser.export3DModel())
        outputs.append(QStringLiteral("3d"));
    if (parser.exportPreview())
        outputs.append(QStringLiteral("preview"));
    if (parser.exportDatasheet())
        outputs.append(QStringLiteral("datasheet"));
    return {
        {QStringLiteral("schema_version"), 1},
        {QStringLiteral("program_version"), version},
        {QStringLiteral("status"), QStringLiteral("planned")},
        {QStringLiteral("target"), capability.id},
        {QStringLiteral("component_ids"), QJsonArray::fromStringList(normalized)},
        {QStringLiteral("input_diagnostics"), inputDiagnostics},
        {QStringLiteral("outputs"), outputs},
        {QStringLiteral("required_outputs"), QJsonArray::fromStringList(parser.requiredOutputs())},
        {QStringLiteral("model_format"),
         parser.export3DModel() ? QJsonValue(capability.embeddedModel ? QStringLiteral("step") : parser.model3DFormat())
                                : QJsonValue(QJsonValue::Null)},
        {QStringLiteral("overwrite_existing"), parser.overwriteExistingFiles()},
        {QStringLiteral("update_mode"), parser.updateMode()},
        {QStringLiteral("output_directory"), output},
        {QStringLiteral("known_paths"), paths},
        {QStringLiteral("upstream_metadata"), QStringLiteral("not_checked")}};
}

}  // namespace EasyKiConverter
