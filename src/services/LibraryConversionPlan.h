#pragma once
#include "ImportEntryIdentity.h"
#include "LibraryImportService.h"
#include "export/LocalFootprintValidation.h"
#include "export/LocalModelSelection.h"
#include "export/PrebuiltSymbolTaskContext.h"
#include "models/ComponentData.h"

#include <QCoreApplication>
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
    QStringList taskIds;  ///< 选择和能力过滤后的实际任务顺序。
    QString error;  ///< 导出开始前就能确定的不可执行原因。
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
            for (const auto& entry : allocator.allocateFile(file))
                add(entry);
        }
        finalize(allocator.renames());
    }

    /**
     * @brief 对 GUI 已选中的条目应用与命令行相同的规则，不重复解析或更改任务编号。
     * @param selected 已分配身份的条目。
     * @param names 本批次原始重命名记录。
     * @param requested 用户导出配置。
     */
    LibraryConversionPlan(const QList<LibraryImportEntry>& selected,
                          const QList<ImportEntryRename>& names,
                          const ExportOptions& requested)
        : deadline(QDeadlineTimer::Forever), options(requested) {
        for (const auto& entry : selected)
            add(entry);
        finalize(names);
    }

private:
    /**
     * @brief 依据用户开关和目标能力分派一个任务。
     * @param entry 已解析的来源条目。
     */
    void add(const LibraryImportEntry& entry) {
        const auto& content = entry.content;  ///< 来源显式指定的子对象。
        const auto& id = entry.identity.taskId;  ///< 唯一任务键。
        const bool symbol = options.exportSymbol && content.hasSymbol();  ///< 当前条目需要符号。
        const bool footprint = options.exportFootprint && targetRouting(options.targetFormat).footprint() &&
                               content.hasFootprint();  ///< 当前条目需要封装。
        if (!symbol && !footprint)
            return;
        taskIds.append(id);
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

    /**
     * @brief 在启动任何写入前验证所选任务的组合关系与制造限制。
     * @param names 已分配的批次名称。
     */
    void finalize(const QList<ImportEntryRename>& names) {
        for (const auto& rename : names) {
            if (tasks.metadataEntries.contains(rename.taskId))
                renames.append(rename);
        }
        const auto route = targetRouting(options.targetFormat);  ///< 所有入口共享的能力。
        if (!route.multipart) {
            for (const auto& symbol : std::as_const(tasks.symbolIrs)) {
                if (symbol.isMultiPart()) {
                    error = QCoreApplication::translate("MainWindow", "目标不支持多部件符号 %1").arg(symbol.name);
                    return;
                }
            }
        }
        if (route.combined() && !symbolIds.isEmpty() && !footprintIds.isEmpty() &&
            tasks.componentIrs.size() != taskIds.size()) {
            error = QCoreApplication::translate("MainWindow", "组合库需要明确的器件关联，请分开导出独立符号和封装");
            return;
        }
        for (const auto& fp : std::as_const(tasks.footprintIrs)) {
            error = localFootprintConflict(fp, options.targetFormat, options.needsEmbeddedModel3DStep());
            if (!error.isEmpty())
                return;
        }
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
