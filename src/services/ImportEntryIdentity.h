#pragma once

/**
 * @file ImportEntryIdentity.h
 * @brief 导入条目身份分配：确定性内部任务 ID 与批次内唯一目标符号名分轨处理。
 * @details CLI 与 GUI 共用本分配器，保证同一导入批次得到一致且大小写稳定的身份；
 *          内部任务 ID 用于条目编号与预构建 IR 映射，目标符号名仅约束目标库内唯一性。
 */

#include "core/ir/ComponentIR.h"

#include <QList>
#include <QSet>
#include <QString>

namespace EasyKiConverter {

/**
 * @brief 目标符号名重命名记录。
 * @details 目标库同名冲突时保留原名与最终目标名，供诊断与转换报告追溯。
 */
struct ImportEntryRename {
    QString taskId;  ///< 发生重命名条目的内部任务 ID。
    QString originalName;  ///< 原始符号名（大小写原样）。
    QString targetName;  ///< 唯一化后的目标符号名。
};

/**
 * @brief 单个导入条目的身份分配结果。
 */
struct ImportEntryIdentity {
    QString taskId;  ///< 确定性内部任务 ID（IMPORT_000001 形式）。
    QString originalName;  ///< 原始符号名（大小写原样，空名保留为空）。
    QString targetName;  ///< 导入批次内唯一的目标符号名。
    bool renamed = false;  ///< 目标名是否因同名冲突被重命名。
};

struct LibraryImportFileResult;

/**
 * @brief 来源库的一条可选任务，子对象仅在来源显式指定关联时共同存在。
 */
struct LibraryImportEntry {
    ImportEntryIdentity identity;  ///< 任务键与未修改的展示名称。
    IR::ComponentIR content;  ///< 完整器件或仅含对应子对象的独立条目。
    QString sourceSymbol;  ///< 原始符号名，用于索引来源诊断。
};

/**
 * @brief 导入批次条目身份分配器。
 * @details 内部任务 ID 按批次内递增序号分配，纯大写 ASCII 加数字、大小写稳定且永远唯一；
 *          目标符号名保留原始大小写，仅在批次内同名时追加 #n 后缀并循环验证全批次唯一。
 */
class ImportEntryIdentityAllocator {
public:
    /**
     * @brief 默认构造分配器，批次内序号从 1 开始。
     */
    ImportEntryIdentityAllocator() = default;

    /**
     * @brief 为下一个导入符号分配完整条目身份。
     * @param originalName 原始符号名（大小写原样）。
     * @return 含内部任务 ID 与唯一目标名的身份条目。
     */
    ImportEntryIdentity allocateNext(const QString& originalName);

    /**
     * @brief 按文件内显式引用登记完整器件，并保留未参与关联的独立条目。
     * @param file 单文件的导入结果。
     */
    QList<LibraryImportEntry> allocateFile(const LibraryImportFileResult& file);

    /**
     * @brief 返回目标名重命名记录。
     * @return 本批次已发生的重命名条目列表。
     */
    QList<ImportEntryRename> renames() const {
        return m_renames;
    }

private:
    /**
     * @brief 分配下一个确定性内部任务 ID。
     * @return 形如 IMPORT_000001 的纯大写 ASCII 标识。
     */
    QString nextTaskId();

    /**
     * @brief 为原始符号名分配批次内唯一目标名。
     * @details 先尝试原名本身，冲突时依次追加 #2、#3 后缀并循环验证全批次唯一。
     * @param originalName 原始符号名（大小写原样）。
     * @param used 当前名称域内已用键。
     * @param folded 是否按文件系统等价名称检查。
     * @return 批次内唯一的目标符号名。
     */
    QString allocateTargetName(const QString& originalName, QSet<QString>& used, bool folded = false);
    QSet<QString> m_footprints;  ///< 封装文件名使用独立的跨平台唯一键。
    QSet<QString> m_components;  ///< 器件名不占用符号与封装的命名空间。

    int m_nextSequence = 1;  ///< 内部任务 ID 的批次内递增序号。
    QSet<QString> m_usedTargetNames;  ///< 本批次已占用的目标符号名集合。
    QList<ImportEntryRename> m_renames;  ///< 本批次目标名重命名记录。
};

}  // namespace EasyKiConverter
