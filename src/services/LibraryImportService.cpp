#include "LibraryImportService.h"

#include "core/altium/AltiumSchLibImporter.h"
#include "core/cadstar/CadstarAdapter.h"
#include "core/kicad/KicadFootprintParser.h"
#include "core/kicad/KicadSymbolConverter.h"
#include "core/kicad/KicadSymbolParser.h"
#include "core/pcad/PcadAdapter.h"
#include "core/xpedition/XpeditionHkpAdapter.h"
#include "core/xpedition/XpeditionSymbolAdapter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>

#include <algorithm>
#include <utility>

namespace EasyKiConverter {

namespace {

/**
 * @brief 只按文件名在用户指定的目录内匹配，不展开环境变量、上级目录或链接。
 * @param result 已完成解析的封装文件。
 * @param directory 可选的模型目录。
 * @param cache 批次级模型缓存与预算。
 */
void resolveModels(LibraryImportFileResult& result, const QString& directory, ModelBatchCache& cache) {
    const QDir root =
        directory.isEmpty() ? QFileInfo(result.filePath).dir() : QDir(directory);  ///< 本次输入的模型目录。
    for (auto& footprint : result.footprints) {  // 当前封装。
        for (auto& model : footprint.models3d) {  // 当前模型引用。
            const QString name = model.name();  ///< 已剥离目录部分的文件名。
            const QString ext = QFileInfo(name).suffix().toLower();  ///< 原始模型类型。
            const QFileInfo file(root, name);  ///< 仅允许直接子文件。
            const bool supported = ext == "step" || ext == "stp" || ext == "wrl";  ///< 可直接使用的本地模型格式。
            const bool allowed = supported && !name.contains(':') && !name.contains('/') && !name.contains('\\') &&
                                 !name.contains(QChar::Null) &&
                                 (!directory.isEmpty() || model.sourceReference == name);  ///< 外部文件须显式选目录。
            const bool inBudget =
                file.size() <= (cache.limit - cache.used) || cache.bytesByPath.contains(file.canonicalFilePath());
            if (allowed && !file.isSymLink() && !file.isJunction() && file.isFile() && file.size() > 0 && inBudget &&
                QFileInfo(file.canonicalFilePath()).absolutePath() == root.canonicalPath()) {
                const QString key = file.canonicalFilePath();  ///< 批次缓存键。
                const auto cached = cache.bytesByPath.constFind(key);  ///< 缓存查找结果。
                QByteArray bytes;  ///< 模型字节快照。
                if (cached != cache.bytesByPath.constEnd()) {
                    bytes = cached.value();
                    ++cache.hits;
                } else {
                    QFile input(file.absoluteFilePath());  ///< 读取模型快照，导出阶段不再访问输入路径。
                    if (input.open(QIODevice::ReadOnly)) {
                        const qint64 remaining = cache.limit - cache.used;  ///< 批次剩余预算。
                        const QByteArray read = input.read(remaining + 1);  ///< 实际读取量也受限。
                        if (read.size() <= remaining && read.size() == file.size() && input.atEnd()) {
                            bytes = read;
                            cache.bytesByPath.insert(key, bytes);
                            cache.used += bytes.size();
                            ++cache.loads;
                        }
                    }
                }
                if (!bytes.isEmpty()) {
                    if (ext == "wrl" && bytes.startsWith("#VRML")) {
                        model.wrlData = bytes;
                        continue;
                    }
                    if (ext != "wrl" && bytes.trimmed().startsWith("ISO-10303-21;") &&
                        bytes.contains("END-ISO-10303-21;")) {
                        model.setStepData(bytes);
                        continue;
                    }
                }
            }
            result.diagnostics.add(
                Parser::ParseSeverity::Warning,
                Parser::ParseScope::Field,
                QStringLiteral("未加载三维模型，请检查目录、格式或大小：%1").arg(model.sourceReference));
        }
    }
}

/**
 * @brief 将 KiCad 符号库字节流解析为 IR 符号列表。
 * @param fileName 源文件路径，写入诊断。
 * @param content 原始文件字节。
 * @param diagnostics 诊断接收器，可为空。
 * @return 解析得到的符号 IR 列表与按符号归属的诊断映射。
 */
Parser::ImportOutcome parseKicadSymbolLibrary(const QString& fileName,
                                              const QByteArray& content,
                                              Parser::ParseDiagnostics* diagnostics) {
    Parser::ImportOutcome outcome;  ///< 解析结果。
    const Parser::KicadSymbolLibrary library =  ///< 格式专用模型。
        Parser::KicadSymbolParser::parseBytes(content, fileName, diagnostics, &outcome.symbolDiagnostics);
    outcome.symbols = KicadSymbolConverter::toIR(library, diagnostics).symbols;
    return outcome;
}

/**
 * @brief 将 Cadstar ASCII 库解析为符号、封装与组件 IR。
 * @param fileName 源文件路径，写入诊断。
 * @param content 原始文件字节。
 * @param diagnostics 诊断接收器，可为空。
 * @return 解析得到的符号、封装与组件 IR。
 */
Parser::ImportOutcome parseCadstarAsciiLibrary(const QString& fileName,
                                               const QByteArray& content,
                                               Parser::ParseDiagnostics* diagnostics) {
    Parser::ImportOutcome outcome;  ///< 解析结果。
    const Parser::CadstarLibrary library = Parser::CadstarParser::parseBytes(content, fileName);  ///< 格式模型。
    if (diagnostics)
        diagnostics->append(library.diagnostics);
    if (library.diagnostics.hasErrors())
        return outcome;
    const CadstarConversionResult converted = CadstarAdapter::toIR(library, diagnostics);  ///< IR 转换结果。
    outcome.symbols = converted.symbols;
    outcome.footprints = converted.footprints;
    outcome.components = converted.components;
    return outcome;
}

/**
 * @brief 将 P-CAD ASCII PCB 解析为封装 IR 列表。
 * @param fileName 源文件路径，写入诊断。
 * @param content 原始文件字节。
 * @param diagnostics 诊断接收器，可为空。
 * @return 解析得到的封装 IR 列表。
 */
Parser::ImportOutcome parsePcadAsciiPcb(const QString& fileName,
                                        const QByteArray& content,
                                        Parser::ParseDiagnostics* diagnostics) {
    Parser::ImportOutcome outcome;  ///< 解析结果。
    const Parser::PcadBoard board = Parser::PcadParser::parseBytes(content, fileName);  ///< 格式模型。
    const PcadConversionResult converted = PcadAdapter::toIR(board, diagnostics);  ///< IR 转换结果。
    outcome.footprints = converted.footprints;
    return outcome;
}

/**
 * @brief 将 Xpedition 符号文件解析为符号 IR。
 * @param fileName 源文件路径，写入诊断。
 * @param content 原始文件字节。
 * @param diagnostics 诊断接收器，可为空。
 * @return 解析得到的符号 IR。
 */
Parser::ImportOutcome parseXpeditionSymbol(const QString& fileName,
                                           const QByteArray& content,
                                           Parser::ParseDiagnostics* diagnostics) {
    Parser::ImportOutcome outcome;  ///< 解析结果。
    const Parser::XpeditionSymbolDocument document =
        Parser::XpeditionSymbolParser::parseBytes(content, fileName);  ///< 格式文档。
    outcome.symbols.append(XpeditionSymbolAdapter::toIR(document, diagnostics));
    return outcome;
}

/**
 * @brief 将 KiCad 封装文件解析为封装 IR。
 * @param fileName 源文件路径，写入诊断。
 * @param content 原始文件字节。
 * @param diagnostics 诊断接收器，可为空。
 * @return 解析得到的封装 IR。
 */
Parser::ImportOutcome parseKicadFootprint(const QString& fileName,
                                          const QByteArray& content,
                                          Parser::ParseDiagnostics* diagnostics) {
    Parser::ImportOutcome outcome;  ///< 解析结果。
    Parser::KicadFootprintDocument document =
        Parser::KicadFootprintParser::parseBytes(content, fileName);  ///< 格式文档。
    if (diagnostics)
        diagnostics->append(document.diagnostics);
    if (document.recognized && !document.diagnostics.hasErrors())
        outcome.footprints.append(document.footprint);
    return outcome;
}

/**
 * @brief 将 Xpedition HKP 组合库解析为封装与组件 IR。
 * @details 无关联符号时仅输出 Cell 封装，器件关联失败写入诊断。
 * @param fileName 源文件路径，写入诊断。
 * @param content 原始文件字节。
 * @param diagnostics 诊断接收器，可为空。
 * @return 解析得到的封装与组件 IR。
 */
Parser::ImportOutcome parseXpeditionHkpLibrary(const QString& fileName,
                                               const QByteArray& content,
                                               Parser::ParseDiagnostics* diagnostics) {
    Parser::ImportOutcome outcome;  ///< 解析结果。
    const Parser::XpeditionHkpDocument document =
        Parser::XpeditionHkpReader::parseBytes(content, fileName);  ///< 格式文档。
    Parser::ParseDiagnostics conversionDiagnostics;  ///< 转换诊断（符号关联缺失降级为警告）。
    // 单文件导入不提供关联符号；Cell 封装仍可导出，器件关联失败记警告。
    const XpeditionHkpConversionResult converted =
        XpeditionHkpAdapter::toIR(document, {}, &conversionDiagnostics);  ///< IR 转换结果。
    outcome.footprints = converted.footprints;
    outcome.components = converted.components;
    if (diagnostics) {
        for (const Parser::ParseDiagnostic& item : conversionDiagnostics.items()) {  // 当前转换诊断。
            const Parser::ParseSeverity severity =  ///< 有封装产出时符号关联缺失降级为警告。
                outcome.footprints.isEmpty() ? item.severity : Parser::ParseSeverity::Warning;
            diagnostics->add(severity, item.scope, item.message, item.entity, item.line);
        }
    }
    return outcome;
}

/**
 * @brief 将 Altium SchLib 解析为符号 IR。
 * @param fileName 源文件路径，写入诊断。
 * @param content 原始文件字节（OLE 二进制，交由读取器处理）。
 * @param diagnostics 诊断接收器，可为空。
 * @return 解析得到的符号 IR。
 */
Parser::ImportOutcome parseAltiumSchLib(const QString& fileName,
                                        const QByteArray& content,
                                        Parser::ParseDiagnostics* diagnostics) {
    Parser::ImportOutcome outcome;  ///< 解析结果。
    Q_UNUSED(content);
    const AltiumSchLibImportResult imported = AltiumSchLibImporter::importFile(fileName);  ///< 导入结果。
    outcome.symbols = imported.symbols;
    if (diagnostics)
        diagnostics->append(imported.diagnostics);
    return outcome;
}

}  // namespace

/**
 * @brief 使用内置导入器注册表构造服务，并挂接内置解析回调。
 */
LibraryImportService::LibraryImportService() : m_registry(&m_ownedRegistry) {
    m_ownedRegistry.registerBuiltInImporters();
    attachBuiltinParseCallbacks(m_ownedRegistry);
}

/**
 * @brief 使用调用方提供的注册表构造服务（不接管所有权）。
 * @param registry 调用方持有的导入器注册表；为空时回退到内置注册表。
 */
LibraryImportService::LibraryImportService(Parser::ImporterRegistry* registry) {
    if (registry) {
        m_registry = registry;
    } else {
        m_registry = &m_ownedRegistry;
        m_ownedRegistry.registerBuiltInImporters();
        attachBuiltinParseCallbacks(m_ownedRegistry);
    }
}

/**
 * @brief 为注册表挂接内置解析回调。
 * @details 当前覆盖 kicad-symbol-lib、cadstar-ascii、pcad-ascii-pcb 与 xpedition-symbol。
 * @param registry 目标注册表。
 */
void LibraryImportService::attachBuiltinParseCallbacks(Parser::ImporterRegistry& registry) {
    registry.setParseCallback(QStringLiteral("kicad-symbol-lib"), &parseKicadSymbolLibrary);
    registry.setParseCallback(QStringLiteral("cadstar-ascii"), &parseCadstarAsciiLibrary);
    registry.setParseCallback(QStringLiteral("pcad-ascii-pcb"), &parsePcadAsciiPcb);
    registry.setParseCallback(QStringLiteral("xpedition-symbol"), &parseXpeditionSymbol);
    registry.setParseCallback(QStringLiteral("kicad-footprint"), &parseKicadFootprint);
    registry.setParseCallback(QStringLiteral("xpedition-hkp"), &parseXpeditionHkpLibrary);
    registry.setParseCallback(QStringLiteral("altium-schlib"), &parseAltiumSchLib);
}

/**
 * @brief 返回当前使用的导入器注册表。
 * @return 注册表只读引用。
 */
const Parser::ImporterRegistry& LibraryImportService::registry() const {
    return *m_registry;
}

/**
 * @brief 只读取一次文件，批次入口另外保留 HKP 解析快照以解析跨文件关系。
 * @param registry 当前注册表。
 * @param filePath 用户选择的路径。
 * @param modelDirectory 模型根目录。
 * @param modelCache 批次模型缓存。
 * @param snapshot 批量导入时保留格式模型，单文件入口传空。
 */
static LibraryImportFileResult readLibraryInput(const Parser::ImporterRegistry& registry,
                                                const QString& filePath,
                                                const QString& modelDirectory,
                                                ModelBatchCache* modelCache,
                                                Parser::XpeditionHkpDocument* snapshot) {
    LibraryImportFileResult fileResult;  ///< 单文件导入结果。
    fileResult.filePath = filePath;
    fileResult.diagnostics.setFilePath(filePath);

    QFile file(filePath);  ///< 输入库文件。
    if (!file.open(QIODevice::ReadOnly)) {
        fileResult.diagnostics.add(Parser::ParseSeverity::Error,
                                   Parser::ParseScope::File,
                                   QStringLiteral("无法打开输入文件: %1").arg(file.errorString()));
        return fileResult;
    }
    const QByteArray content = file.readAll();  ///< 文件原始字节。
    file.close();

    const Parser::ImporterDescriptor* importer = registry.detect(filePath, content);  ///< 命中的导入器。
    if (!importer) {
        fileResult.diagnostics.add(Parser::ParseSeverity::Error,
                                   Parser::ParseScope::File,
                                   QStringLiteral("无法识别的库文件格式: %1").arg(QFileInfo(filePath).fileName()));
        return fileResult;
    }
    fileResult.importerId = importer->id;

    if (!importer->parse) {
        fileResult.diagnostics.add(Parser::ParseSeverity::Error,
                                   Parser::ParseScope::File,
                                   QStringLiteral("导入器 %1 尚未支持解析").arg(importer->displayName));
        return fileResult;
    }

    const auto builtin = importer->parse.target<decltype(&parseXpeditionHkpLibrary)>();  ///< 自定义回调仍由注册表负责。
    if (snapshot && builtin && *builtin == &parseXpeditionHkpLibrary) {
        *snapshot = Parser::XpeditionHkpReader::parseBytes(content, filePath, true);
        fileResult.diagnostics.append(snapshot->diagnostics);
        return fileResult;
    }
    const Parser::ImportOutcome outcome = importer->parse(filePath, content, &fileResult.diagnostics);  ///< 解析结果。
    fileResult.symbols = outcome.symbols;
    fileResult.footprints = outcome.footprints;
    // 模型解析由 importFiles 以批次缓存统一执行；单文件入口在末尾单独解析。
    fileResult.components = outcome.components;
    fileResult.symbolDiagnostics = outcome.symbolDiagnostics;
    if (fileResult.importerId == QStringLiteral("kicad-footprint") && !fileResult.diagnostics.hasErrors()) {
        ModelBatchCache localCache;  ///< 单文件入口无共享缓存时使用本地预算。
        resolveModels(fileResult, modelDirectory, modelCache ? *modelCache : localCache);
    }
    fileResult.ok = !fileResult.diagnostics.hasErrors() && fileResult.hasExportableIr();
    return fileResult;
}

/**
 * @brief 单文件入口保留原始解析回调。
 * @param filePath 输入路径。
 * @param modelDirectory 模型根目录。
 * @param modelCache 模型预算。
 */
LibraryImportFileResult LibraryImportService::importFile(const QString& filePath,
                                                         const QString& modelDirectory,
                                                         ModelBatchCache* modelCache) const {
    return readLibraryInput(*m_registry, filePath, modelDirectory, modelCache, nullptr);
}

/**
 * @brief 只在用户选择的 HKP 和符号间解析明确的 Part、Cell 和 Padstack 引用。
 * @param files 单文件结果，保留输入顺序和诊断归属。
 * @param documents 按输入序号索引的原始 HKP 快照。
 */
static void linkHkpInputs(QList<LibraryImportFileResult>& files,
                          const QMap<int, Parser::XpeditionHkpDocument>& documents) {
    if (documents.isEmpty())
        return;
    QMap<QString, IR::SymbolComponentIR> symbols;  ///< 用格式内部的符号名查找，不使用文件名。
    QSet<QString> ambiguous;  ///< 多个来源声明同一键时禁止自动绑定。
    for (const auto& file : std::as_const(files)) {  // 不能跨格式按名称推断。
        if (file.importerId != "xpedition-symbol" || !file.ok)
            continue;
        for (const auto& symbol : file.symbols) {  // 已解析的 Xpedition 符号。
            if (symbols.contains(symbol.name))
                ambiguous.insert(symbol.name);
            symbols.insert(symbol.name, symbol);
        }
    }
    QList<Parser::SectionNode> sections;  ///< 合并前保留原始层次，不跨单位换算原始字段。
    auto unit = Parser::LengthUnit::Unknown;  ///< 只允许同一单位的几何文件组合。
    int owner = -1;  ///< 用含 Part 的文件作为组合器件来源。
    bool incompatible = false;  ///< 单位不匹配或同批多个 Part 数据库。
    for (auto it = documents.cbegin(); it != documents.cend(); ++it) {  // 按用户选择顺序处理来源。
        if (!it->isRecognized() || it->diagnostics.hasErrors())
            continue;
        if (std::any_of(it->sections.cbegin(), it->sections.cend(), [](const auto& section) {
                return section.keyword.compare("NUMBER", Qt::CaseInsensitive) == 0;
            })) {
            if (owner >= 0)
                incompatible = true;
            owner = it.key();
        }
        if (unit == Parser::LengthUnit::Unknown)
            unit = it->unit;
        if (it->unit != Parser::LengthUnit::Unknown && it->unit != unit)
            incompatible = true;
        sections.append(it->sections);
    }
    if (owner < 0) {
        for (auto it = documents.cbegin(); it != documents.cend(); ++it) {  // 无器件引用的单独 Cell 继续走文件级转换。
            auto& file = files[it.key()];  ///< 当前单文件结果。
            Parser::ParseDiagnostics diagnostics;  ///< 附属定义缺失保留显式诊断。
            const auto model = Parser::XpeditionHkpModelParser::parse(
                it->sections, it->unit, &file.diagnostics);  ///< 没有器件数据库时独立校验。
            const auto converted = XpeditionHkpAdapter::toIR(model, symbols, &diagnostics);  ///< 独立封装。
            file.footprints = converted.footprints;
            for (const auto& item : diagnostics.items())
                file.diagnostics.add(file.footprints.isEmpty() ? item.severity : Parser::ParseSeverity::Warning,
                                     item.scope,
                                     item.message,
                                     item.entity,
                                     item.line);
            file.ok = file.hasExportableIr() && !file.diagnostics.hasErrors();
        }
        return;
    }
    auto& database = files[owner];  ///< 器件关联诊断的归属文件。
    if (incompatible) {
        database.diagnostics.add(Parser::ParseSeverity::Error,
                                 Parser::ParseScope::File,
                                 QStringLiteral("Xpedition 批次的单位不同或存在多个器件数据库"));
        return;
    }
    const auto model = Parser::XpeditionHkpModelParser::parse(
        sections, unit, &database.diagnostics);  ///< 统一检查重复定义和显式引用。
    for (const auto& part : model.parts) {  // 只检查被实际引用的符号。
        if (ambiguous.contains(part.symbol)) {
            database.diagnostics.add(Parser::ParseSeverity::Error,
                                     Parser::ParseScope::Symbol,
                                     QStringLiteral("Xpedition 符号引用歧义：%1").arg(part.symbol));
            return;
        }
    }
    const auto converted =
        XpeditionHkpAdapter::toIR(model, symbols, &database.diagnostics);  ///< 全部引用在同一批次解析。
    if (database.diagnostics.hasErrors())
        return;
    database.components = converted.components;
    database.footprints = converted.footprints;
    for (auto it = documents.cbegin(); it != documents.cend(); ++it) {  // 辅助文件成功参与组装，不单独输出条目。
        files[it.key()].ok =
            it->isRecognized() && !files[it.key()].diagnostics.hasErrors() && database.hasExportableIr();
    }
    for (const auto& component : database.components) {  // 已被显式引用的符号仅在器件行输出。
        for (auto& file : files) {
            if (file.importerId == "xpedition-symbol" && file.ok && file.symbols.size() == 1 &&
                file.symbols.first().name == component.symbol.name) {
                database.symbols.append(file.symbols.first());
                file.symbols.clear();
                break;
            }
        }
    }
}

/**
 * @brief 批量导入库文件。
 * @param filePaths 输入文件路径列表。
 * @return 汇总导入结果；单文件失败不影响其他文件。
 */
LibraryImportResult LibraryImportService::importFiles(const QStringList& filePaths,
                                                      const QString& modelDirectory,
                                                      ModelBatchCache* modelCache) const {
    LibraryImportResult result;  ///< 批量导入汇总结果。
    QStringList expanded;  ///< 保持输入顺序，封装库内部按文件名稳定展开。
    for (const QString& path : filePaths) {  // 用户选择的文件或封装库。
        const QFileInfo info(path);  ///< 原始路径类型。
        if (info.isDir() && info.suffix().compare("pretty", Qt::CaseInsensitive) == 0) {
            const auto files = QDir(path).entryInfoList(
                {"*.kicad_mod"}, QDir::Files | QDir::NoSymLinks, QDir::Name);  ///< 不递归扫描。
            if (files.isEmpty()) {
                LibraryImportFileResult empty;  ///< 空库也应作为失败文件显示。
                empty.filePath = path;
                empty.diagnostics.setFilePath(path);
                empty.diagnostics.add(Parser::ParseSeverity::Error,
                                      Parser::ParseScope::File,
                                      QStringLiteral("封装库中没有 .kicad_mod 文件"));
                result.files.append(empty);
            }
            for (const auto& file : files)  // 当前库中的封装文件。
                expanded.append(file.absoluteFilePath());
        } else {
            expanded.append(path);
        }
    }
    ModelBatchCache localCache;  ///< 未提供外部缓存时使用本地批次缓存。
    ModelBatchCache& batchCache = modelCache ? *modelCache : localCache;  ///< 批次级模型缓存，多封装共享。
    QMap<int, Parser::XpeditionHkpDocument> documents;  ///< 本批次用户选择的 HKP 文件。
    for (const QString& filePath : expanded) {  // 每份输入仅打开一次。
        Parser::XpeditionHkpDocument snapshot;  ///< 临时格式快照。
        const auto input =
            readLibraryInput(*m_registry, filePath, modelDirectory, &batchCache, &snapshot);  ///< 当前导入结果。
        if (snapshot.isRecognized())
            documents.insert(result.files.size(), snapshot);
        result.files.append(input);
    }
    linkHkpInputs(result.files, documents);
    for (const auto& fileResult : std::as_const(result.files)) {  // 关联结束后汇总，不重复统计子对象。
        result.diagnostics.append(fileResult.diagnostics);
        for (const IR::SymbolComponentIR& symbol : fileResult.symbols) {  // 当前解析出的符号。
            result.symbols.append(symbol);
        }
        for (const IR::FootprintComponentIR& footprint : fileResult.footprints) {  // 当前解析出的封装。
            result.footprints.append(footprint);
        }
        for (const IR::ComponentIR& component : fileResult.components) {  // 当前解析出的组件。
            result.components.append(component);
        }
    }
    return result;
}

}  // namespace EasyKiConverter
