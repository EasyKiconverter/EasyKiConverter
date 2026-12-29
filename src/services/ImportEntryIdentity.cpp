#include "ImportEntryIdentity.h"

#include "LibraryImportService.h"

namespace EasyKiConverter {

/**
 * @brief 为下一个导入符号分配完整条目身份。
 * @param originalName 原始符号名（大小写原样）。
 * @return 含内部任务 ID 与唯一目标名的身份条目。
 */
ImportEntryIdentity ImportEntryIdentityAllocator::allocateNext(const QString& originalName) {
    ImportEntryIdentity identity;  ///< 当前符号的身份分配结果。
    identity.taskId = nextTaskId();
    identity.originalName = originalName;
    identity.targetName = allocateTargetName(originalName, m_usedTargetNames);
    identity.renamed = identity.targetName != originalName;
    if (identity.renamed) {
        ImportEntryRename rename;  ///< 当前符号的重命名记录。
        rename.taskId = identity.taskId;
        rename.originalName = identity.originalName;
        rename.targetName = identity.targetName;
        m_renames.append(rename);
    }
    return identity;
}

/**
 * @brief 分配下一个确定性内部任务 ID。
 * @return 形如 IMPORT_000001 的纯大写 ASCII 标识。
 */
QString ImportEntryIdentityAllocator::nextTaskId() {
    // 固定六位序号保证大小写稳定且可排序，命名空间不与 LCSC 编号冲突。
    const QString taskId = QStringLiteral("IMPORT_%1").arg(m_nextSequence, 6, 10, QLatin1Char('0'));
    ++m_nextSequence;
    return taskId;
}

/**
 * @brief 为原始符号名分配批次内唯一目标名。
 * @details 先尝试原名本身，冲突时依次追加 #2、#3 后缀并循环验证全批次唯一。
 * @param originalName 原始符号名（大小写原样）。
 * @param used 当前名称域内已用键。
 * @param folded 是否执行跨平台名称折叠。
 * @return 批次内唯一的目标符号名。
 */
QString ImportEntryIdentityAllocator::allocateTargetName(const QString& originalName,
                                                         QSet<QString>& used,
                                                         bool folded) {
    // 空名回退到占位名，保证目标库符号名非空。
    const QString baseName = originalName.isEmpty() ? QStringLiteral("SYMBOL") : originalName;  ///< 目标名的基础名称。
    QString candidate = baseName;  ///< 当前候选目标名。
    int suffix = 2;  ///< 冲突时追加的 #n 后缀序号。
    // 循环验证全批次唯一，避免只查一次导致的二次冲突覆盖。
    const auto key = [folded](const QString& name) {
        return folded ? name.normalized(QString::NormalizationForm_C).toCaseFolded() : name;
    };  ///< 文件输出不允许大小写或组合字符冲突。
    while (used.contains(key(candidate))) {
        candidate = QStringLiteral("%1#%2").arg(baseName).arg(suffix);
        ++suffix;
    }
    used.insert(key(candidate));
    return candidate;
}

/**
 * @brief 优先登记完整器件，独立符号和封装不按名称自动配对。
 * @param file 保持原始对象关系的导入文件。
 */
QList<LibraryImportEntry> ImportEntryIdentityAllocator::allocateFile(const LibraryImportFileResult& file) {
    QList<LibraryImportEntry> entries;  ///< 保留文件内的确定性顺序。
    QMap<QString, QString> linkedSymbols;  ///< 仅在当前文件的显式器件引用间共享。
    QMap<QString, QString> linkedFootprints;  ///< 避免跨文件错误复用同名封装。
    const auto assign = [&](const QString& name, QSet<QString>& domain, const QString& id, bool folded = false) {
        const auto target = allocateTargetName(name, domain, folded);  ///< 唯一化后的目标名。
        if (target != name)
            m_renames.append({id, name, target});
        return target;
    };  ///< 按任务记录器件和子对象的重命名。
    for (const auto& component : file.components) {  // Adapter 已确认的关联。
        if (!component.hasSymbol() || !component.hasFootprint())
            continue;
        LibraryImportEntry entry;  ///< 一条完整器件任务。
        entry.content = component;
        entry.content.definitionSource = file.filePath;
        entry.content.sourceSymbolName = component.symbol.name;
        entry.content.sourceFootprintName = component.footprint.name;
        const auto id = nextTaskId();  ///< 内部任务编号。
        entry.content.name = assign(component.name, m_components, id);
        entry.identity = {id, component.name, entry.content.name, component.name != entry.content.name};
        entry.sourceSymbol = component.symbol.name;
        if (!linkedSymbols.contains(entry.sourceSymbol))
            linkedSymbols.insert(entry.sourceSymbol, assign(entry.sourceSymbol, m_usedTargetNames, id));
        const auto& package = component.footprint.name;  ///< 显式关联的源封装。
        if (!linkedFootprints.contains(package))
            linkedFootprints.insert(package, assign(package, m_footprints, id, true));
        entry.content.symbol.name = linkedSymbols.value(entry.sourceSymbol);
        entry.content.footprint.name = linkedFootprints.value(package);
        entry.content.package = entry.content.footprint.name;
        entry.content.symbol.footprintName = entry.content.package;
        if (!entry.content.symbol.footprintNames.contains(entry.content.package))
            entry.content.symbol.footprintNames.prepend(entry.content.package);
        entries.append(entry);
    }
    for (const auto& symbol : file.symbols) {  // 独立符号不消费封装命名空间。
        if (linkedSymbols.contains(symbol.name))
            continue;
        LibraryImportEntry entry;  ///< 独立符号条目。
        entry.identity = allocateNext(symbol.name);
        entry.sourceSymbol = symbol.name;
        entry.content.symbol = symbol;
        entry.content.symbol.name = entry.identity.targetName;
        entries.append(entry);
    }
    for (const auto& footprint : file.footprints) {  // 同名符号不代表器件关系。
        if (linkedFootprints.contains(footprint.name))
            continue;
        LibraryImportEntry entry;  ///< 独立封装条目。
        entry.content.footprint = footprint;
        const auto id = nextTaskId();  ///< 当前独立封装的任务号。
        const auto target = assign(footprint.name, m_footprints, id, true);  ///< 唯一文件名称。
        entry.identity = {id, footprint.name, target, target != footprint.name};
        entry.content.footprint.name = target;
        entries.append(entry);
    }
    return entries;
}

}  // namespace EasyKiConverter
