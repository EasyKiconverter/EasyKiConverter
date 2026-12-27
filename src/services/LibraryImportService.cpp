#include "LibraryImportService.h"

#include "core/kicad/KicadSymbolConverter.h"
#include "core/kicad/KicadSymbolParser.h"

#include <QFile>
#include <QFileInfo>

namespace EasyKiConverter {

namespace {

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

}  // namespace

/**
 * @brief 使用内置导入器注册表构造服务，并挂接 KiCad 解析回调。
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
 * @brief 为注册表挂接内置解析回调（当前含 kicad-symbol-lib）。
 * @param registry 目标注册表。
 */
void LibraryImportService::attachBuiltinParseCallbacks(Parser::ImporterRegistry& registry) {
    registry.setParseCallback(QStringLiteral("kicad-symbol-lib"), &parseKicadSymbolLibrary);
}

/**
 * @brief 返回当前使用的导入器注册表。
 * @return 注册表只读引用。
 */
const Parser::ImporterRegistry& LibraryImportService::registry() const {
    return *m_registry;
}

/**
 * @brief 导入单个库文件。
 * @param filePath 输入文件路径。
 * @return 单文件导入结果。
 */
LibraryImportFileResult LibraryImportService::importFile(const QString& filePath) const {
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

    const Parser::ImporterDescriptor* importer = m_registry->detect(filePath, content);  ///< 命中的导入器。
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

    const Parser::ImportOutcome outcome = importer->parse(filePath, content, &fileResult.diagnostics);  ///< 解析结果。
    fileResult.symbols = outcome.symbols;
    fileResult.symbolDiagnostics = outcome.symbolDiagnostics;
    fileResult.ok = !fileResult.diagnostics.hasErrors() && !outcome.symbols.isEmpty();
    return fileResult;
}

/**
 * @brief 批量导入库文件。
 * @param filePaths 输入文件路径列表。
 * @return 汇总导入结果；单文件失败不影响其他文件。
 */
LibraryImportResult LibraryImportService::importFiles(const QStringList& filePaths) const {
    LibraryImportResult result;  ///< 批量导入汇总结果。
    for (const QString& filePath : filePaths) {  // 当前输入文件路径。
        const LibraryImportFileResult fileResult = importFile(filePath);  ///< 当前文件导入结果。
        result.diagnostics.append(fileResult.diagnostics);
        result.files.append(fileResult);
        for (const IR::SymbolComponentIR& symbol : fileResult.symbols) {  // 当前解析出的符号。
            result.symbols.append(symbol);
        }
    }
    return result;
}

}  // namespace EasyKiConverter
