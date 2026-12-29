#pragma once
#include "ImportEntryIdentity.h"
#include "LibraryImportService.h"
#include "export/LocalModelSelection.h"
#include "export/PrebuiltSymbolTaskContext.h"
#include "models/ComponentData.h"

#include <QDeadlineTimer>

#include <utility>

namespace EasyKiConverter {

/**
 * @brief 在执行前确定本地输入身份、启用的阶段和可用模型格式。
 */
struct LibraryConversionPlan {
    QDeadlineTimer deadline;  ///< 从开始导入到最后一次提交共用的单调时钟期限。
    LibraryImportResult inputs;  ///< 实际导入快照，模型字节与任务共享。
    PrebuiltSymbolTaskContext tasks;  ///< 实际写入使用的条目。
    ExportOptions options;  ///< 根据输入和选择收敛后的选项。
    QList<ImportEntryRename> renames;  ///< 名称分配记录。
    QStringList symbolIds;  ///< 需要符号的任务。
    QStringList footprintIds;  ///< 需要封装的任务。
    int modelCount = 0;  ///< 已选模型引用数，包含同一资源的多次放置。
    int failedInputs = 0;  ///< 无法导入的源文件数。

    /**
     * @brief 一次导入并登记实际可用的产物，不创建任何输出。
     * @param files 显式输入的库路径。
     * @param requested 用户选择及目标格式选项。
     * @param timeoutSeconds 全任务时限，零表示不限制。
     */
    LibraryConversionPlan(const QStringList& files, const ExportOptions& requested, int timeoutSeconds = 0)
        : deadline(timeoutSeconds > 0 ? QDeadlineTimer(qint64(timeoutSeconds) * 1000, Qt::PreciseTimer)
                                      : QDeadlineTimer(QDeadlineTimer::Forever))
        , inputs(LibraryImportService().importFiles(files))
        , options(requested) {
        ImportEntryIdentityAllocator allocator;  ///< 按输入文件分配稳定身份。
        for (const auto& file : inputs.files) {  // 每个文件独立处理关联。
            if (!file.ok)
                ++failedInputs;
            for (const auto& entry : allocator.allocateFile(file)) {  // 完整器件仅登记一次。
                const auto& content = entry.content;  ///< 来源显式指定的子对象。
                const auto& id = entry.identity.taskId;  ///< 唯一任务键。
                const bool symbol = requested.exportSymbol && content.hasSymbol();  ///< 当前条目需要符号。
                const bool footprint = requested.exportFootprint && content.hasFootprint();  ///< 当前条目需要封装。
                if (!symbol && !footprint)
                    continue;
                auto data = QSharedPointer<ComponentData>::create();  ///< 本地展示数据，不参与在线加载。
                data->setLcscId(id);
                data->setName(entry.identity.originalName);
                tasks.metadataEntries.insert(id, data);
                if (symbol) {
                    tasks.symbolIrs.insert(id, content.symbol);
                    symbolIds.append(id);
                }
                if (footprint) {
                    tasks.footprintIrs.insert(id, content.footprint);
                    footprintIds.append(id);
                }
                if (symbol && footprint)
                    tasks.componentIrs.insert(id, content);
            }
        }
        renames = allocator.renames();
        options.exportSymbol = !symbolIds.isEmpty();
        options.exportFootprint = !footprintIds.isEmpty();
        options.exportPreviewImages = false;
        options.exportDatasheet = false;
        selectLocalModels(options, tasks.footprintIrs);
        if (options.exportModel3D) {
            int formats = 0;  ///< 实际存在且选中的格式集合。
            for (const auto& fp : std::as_const(tasks.footprintIrs)) {  // 统计模型放置，不重新读取外部文件。
                for (const auto& model : fp.models3d) {  // 保留模型独立格式。
                    if (options.needsEmbeddedModel3DStep() && model.hasStepData()) {
                        formats |= ExportOptions::MODEL_3D_FORMAT_STEP;
                        ++modelCount;
                    } else if (options.targetFormat == TargetEdaFormat::KiCad && options.needsModel3DWrl() &&
                               !model.wrlData.isEmpty()) {
                        formats |= ExportOptions::MODEL_3D_FORMAT_WRL;
                        ++modelCount;
                    }
                }
            }
            options.exportModel3DFormat = formats;
        }
    }
};

}  // namespace EasyKiConverter
