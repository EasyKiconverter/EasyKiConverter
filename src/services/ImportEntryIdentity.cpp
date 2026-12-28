#include "ImportEntryIdentity.h"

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
    identity.targetName = allocateTargetName(originalName);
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
 * @return 批次内唯一的目标符号名。
 */
QString ImportEntryIdentityAllocator::allocateTargetName(const QString& originalName) {
    // 空名回退到占位名，保证目标库符号名非空。
    const QString baseName = originalName.isEmpty() ? QStringLiteral("SYMBOL") : originalName;  ///< 目标名的基础名称。
    QString candidate = baseName;  ///< 当前候选目标名。
    int suffix = 2;  ///< 冲突时追加的 #n 后缀序号。
    // 循环验证全批次唯一，避免只查一次导致的二次冲突覆盖。
    while (m_usedTargetNames.contains(candidate)) {
        candidate = QStringLiteral("%1#%2").arg(baseName).arg(suffix);
        ++suffix;
    }
    m_usedTargetNames.insert(candidate);
    return candidate;
}

}  // namespace EasyKiConverter
