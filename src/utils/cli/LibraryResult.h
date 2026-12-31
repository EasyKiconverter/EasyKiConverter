#pragma once

#include "services/LibraryConversionPlan.h"

#include <QJsonArray>
#include <QJsonObject>

namespace EasyKiConverter {

/**
 * @brief 将各阶段的最终快照还原为按来源条目统计的机器结果。
 */
struct LibraryResult {
    ExportTypeProgress symbols;  ///< 已结束或中断的独立符号阶段。
    ExportTypeProgress footprints;  ///< 封装或组合库阶段。

    /**
     * @brief 仅统计已提交路径，未执行的阶段保留明确状态。
     * @param plan 当前任务计划。
     * @param termination 超时或取消的原因，正常结束时为空。
     * @param output 保留原阶段计数的结果。
     */
    void append(const LibraryConversionPlan& plan, const QString& termination, QJsonObject& output) const {
        QJsonArray entries;  ///< 按任务顺序输出稳定结果。
        QStringList generated;  ///< 已提交的产物路径。
        QStringList reused;  ///< 未重新生成的已有路径。
        int succeeded = 0;  ///< 全部请求成功的任务数。
        int failed = 0;  ///< 至少一项失败的任务数。
        int skipped = 0;  ///< 仅含跳过项的任务数。
        int unfinished = 0;  ///< 终止时尚未完成的任务数。
        const bool combined = targetRouting(plan.options.targetFormat).combined();  ///< 组合目标按单个事务计数。
        for (const auto& id : plan.taskIds) {  // 每个物理器件只计一次。
            QJsonObject products;  ///< 本条目的实际阶段结果。
            bool success = false;  ///< 至少一项成功或复用。
            bool failure = false;  ///< 至少一项写入失败。
            bool pending = false;  ///< 未执行或在提交前终止。
            const auto collect = [&](const QString& type, const ExportTypeProgress& progress) {
                const auto item = progress.itemStatus.value(id);  ///< 从最终快照读取，不推断文件存在性。
                QString state;  ///< 当前产物的终态。
                if (item.isSuccess()) {
                    success = true;
                    state = item.reusedOutput ? "reused" : "success";
                    generated.append(item.generatedPaths);
                    reused.append(item.reusedPaths);
                } else if (item.status == ExportItemStatus::Status::Skipped) {
                    state = "skipped";
                } else if (item.status == ExportItemStatus::Status::Failed &&
                           (termination.isEmpty() || !item.errorMessage.contains("cancel", Qt::CaseInsensitive))) {
                    state = "failed";
                    failure = true;
                } else {
                    pending = true;
                    state = termination.isEmpty() ? QStringLiteral("not_started") : termination;
                }
                products.insert(type,
                                QJsonObject{{"status", state},
                                            {"error", item.errorMessage},
                                            {"generated_paths", QJsonArray::fromStringList(item.generatedPaths)},
                                            {"reused_paths", QJsonArray::fromStringList(item.reusedPaths)},
                                            {"diagnostics", QJsonArray::fromStringList(item.diagnostics)}});
            };  ///< 仅收集任务实际请求的阶段。
            const bool symbol = plan.tasks.symbolIrs.contains(id);  ///< 当前条目是否选中符号。
            const bool footprint = plan.tasks.footprintIrs.contains(id);  ///< 当前条目是否选中封装。
            if (symbol && !combined)
                collect("symbol", symbols);
            if (footprint || combined)
                collect(combined && symbol ? (footprint ? "component" : "symbol") : "footprint", footprints);
            QString status;  ///< 多阶段的统一任务结论。
            if (failure) {
                ++failed;
                status = success ? "partial_failure" : "failed";
            } else if (pending) {
                ++unfinished;
                status = termination.isEmpty() ? QStringLiteral("not_started") : termination;
            } else if (success) {
                ++succeeded;
                status = "success";
            } else {
                ++skipped;
                status = "skipped";
            }
            entries.append(QJsonObject{{"task_id", id},
                                       {"name", plan.tasks.metadataEntries.value(id)->name()},
                                       {"status", status},
                                       {"products", products}});
        }
        generated.removeDuplicates();
        reused.removeDuplicates();
        output.insert("entries", entries);
        output.insert("entry_success_count", succeeded);
        output.insert("entry_failed_count", failed);
        output.insert("entry_skipped_count", skipped);
        output.insert("entry_unfinished_count", unfinished);
        output.insert("generated_paths", QJsonArray::fromStringList(generated));
        output.insert("reused_paths", QJsonArray::fromStringList(reused));
    }
};

}  // namespace EasyKiConverter
