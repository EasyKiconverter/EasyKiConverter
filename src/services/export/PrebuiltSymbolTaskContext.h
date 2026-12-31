#pragma once

/**
 * @file PrebuiltSymbolTaskContext.h
 * @brief 本地导入预构建条目的任务上下文：随任务请求一次性传入，任务级隔离。
 * @details 与导出任务绑定后整体接收，被拒绝的启动不修改任何共享状态；
 *          普通导出任务未传上下文时从空映射开始，不可能继承上一任务的残留。
 */

#include "core/ir/ComponentIR.h"
#include "core/ir/FootprintIR.h"
#include "core/ir/SymbolIR.h"

#include <QMap>
#include <QSharedPointer>
#include <QStringList>

namespace EasyKiConverter {

class ComponentData;

/**
 * @brief 本地导入预构建条目的任务上下文。
 * @details 以内部任务 ID 为键，携带预构建符号/封装 IR 与展示元数据；
 *          展示名保留原始符号名，目标符号名由 IR.name 承载。
 */
struct PrebuiltSymbolTaskContext {
    QMap<QString, IR::SymbolComponentIR> symbolIrs;  ///< 内部任务 ID 到预构建符号 IR 的映射。
    QMap<QString, IR::FootprintComponentIR> footprintIrs;  ///< 内部任务 ID 到预构建封装 IR 的映射。
    QMap<QString, QSharedPointer<ComponentData>> metadataEntries;  ///< 内部任务 ID 到展示元数据条目的映射。

    QMap<QString, IR::ComponentIR> componentIrs;  ///< 来源明确关联的完整器件，不能仅凭同名子对象构造。

    /**
     * @brief 同一任务同时提供组合库输入和独立库所需子对象。
     * @param taskId 内部编号。
     * @param component 来源明确的完整器件。
     */
    void insertComponent(const QString& taskId, const IR::ComponentIR& component) {
        componentIrs.insert(taskId, component);
        symbolIrs.insert(taskId, component.symbol);
        footprintIrs.insert(taskId, component.footprint);
    }

    /**
     * @brief 判断上下文是否不含预构建条目。
     * @return 无预构建条目时返回 true。
     */
    bool isEmpty() const {
        return symbolIrs.isEmpty() && footprintIrs.isEmpty() && componentIrs.isEmpty();
    }

    /**
     * @brief 过滤出指定内部任务 ID 对应的子集。
     * @param taskIds 需要保留的内部任务 ID 列表。
     * @return 仅含指定条目的上下文副本，供重试只保留当前任务所需数据。
     */
    PrebuiltSymbolTaskContext filtered(const QStringList& taskIds) const {
        PrebuiltSymbolTaskContext subset;  ///< 过滤后的任务上下文副本。
        for (const QString& taskId : taskIds) {  // 当前需要保留的内部任务 ID。
            const auto component = componentIrs.constFind(taskId);  ///< 重试时保持器件属性与关联不变。
            if (component != componentIrs.cend())
                subset.insertComponent(taskId, component.value());
            const auto symbolIt = symbolIrs.constFind(taskId);  ///< 预构建符号 IR 查找结果。
            if (symbolIt != symbolIrs.constEnd()) {
                subset.symbolIrs.insert(taskId, symbolIt.value());
            }
            const auto footprintIt = footprintIrs.constFind(taskId);  ///< 预构建封装 IR 查找结果。
            if (footprintIt != footprintIrs.constEnd()) {
                subset.footprintIrs.insert(taskId, footprintIt.value());
            }
            const auto metaIt = metadataEntries.constFind(taskId);  ///< 展示元数据条目查找结果。
            if (metaIt != metadataEntries.constEnd()) {
                subset.metadataEntries.insert(taskId, metaIt.value());
            }
        }
        return subset;
    }
};

}  // namespace EasyKiConverter
