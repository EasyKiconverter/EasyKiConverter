#include "ExportRunPlan.h"

#include "models/ComponentData.h"

#include <algorithm>

namespace EasyKiConverter {

/**
 * @brief 计算需要等待完成的外部导出阶段数量。
 * @return 需要等待的阶段数量。
 */
int ExportRunPlan::runningStageCount() const {
    return (enableSymbol ? 1 : 0) + (enableFootprint ? 1 : 0) + (runExternalModel3DStage ? 1 : 0) +
           (enablePreview ? 1 : 0) + (enableDatasheet ? 1 : 0);
}

/**
 * @brief 按照服务进度统计使用的固定顺序返回导出类型名称。
 * @return 按执行顺序排列的导出类型名称。
 */
QStringList ExportRunPlan::progressTypeNames() const {
    QStringList typeNames;  ///< 按执行顺序排列的导出类型名称。
    if (enableSymbol) {
        typeNames.append(QStringLiteral("Symbol"));
    }
    if (enableFootprint) {
        typeNames.append(symbolOnlyCombinedLibrary ? QStringLiteral("Symbol") : QStringLiteral("Footprint"));
    }
    if (enableModel3D) {
        typeNames.append(QStringLiteral("Model3D"));
    }
    if (enablePreview) {
        typeNames.append(QStringLiteral("PreviewImages"));
    }
    if (enableDatasheet) {
        typeNames.append(QStringLiteral("Datasheet"));
    }
    return typeNames;
}

/**
 * @brief 根据导出选项和缓存数据生成阶段执行计划。
 * @param options 当前导出选项。
 * @param componentIds 待导出的元器件编号列表。
 * @param cachedData 已加载的元器件缓存数据。
 * @param prebuiltSymbolIds 已提供预构建符号 IR 的元件编号集合。
 * @param prebuiltFootprintIds 已提供预构建封装 IR 的元件编号集合。
 * @return 导出阶段计划及可导出、缺失数据的元器件列表。
 */
ExportRunPlan buildExportRunPlan(const ExportOptions& options,
                                 const QStringList& componentIds,
                                 const QMap<QString, QSharedPointer<ComponentData>>& cachedData,
                                 const QSet<QString>& prebuiltSymbolIds,
                                 const QSet<QString>& prebuiltFootprintIds) {
    ExportRunPlan plan;  ///< 根据选项生成的导出阶段计划。
    const bool combinedTarget =
        options.targetFormat == TargetEdaFormat::Eagle || options.targetFormat == TargetEdaFormat::Cadstar ||
        options.targetFormat == TargetEdaFormat::Allegro || options.targetFormat == TargetEdaFormat::LibrePcb ||
        options.targetFormat == TargetEdaFormat::Horizon;  ///< 是否由目标格式统一写入组合库。
    const bool embeddedModelTarget =
        options.targetFormat == TargetEdaFormat::Altium || options.targetFormat == TargetEdaFormat::Allegro ||
        options.targetFormat == TargetEdaFormat::LibrePcb ||
        options.targetFormat == TargetEdaFormat::Horizon;  ///< 是否将三维模型关联写入目标库。
    // 仅符号模式仍由组合库写入阶段负责，但进度需要展示为 Symbol。
    plan.symbolOnlyCombinedLibrary = combinedTarget && options.exportSymbol && !options.exportFootprint;
    // Eagle/CADSTAR 的组合库由封装阶段统一写入，符号单独导出也复用同一文件事务。
    plan.enableSymbol =
        options.exportSymbol && options.targetFormat != TargetEdaFormat::Allegro &&
        options.targetFormat != TargetEdaFormat::Eagle && options.targetFormat != TargetEdaFormat::Cadstar &&
        options.targetFormat != TargetEdaFormat::LibrePcb && options.targetFormat != TargetEdaFormat::Horizon;
    // OrCAD Capture XML 只承载符号和封装名称属性，PCB 封装几何由其他目标库负责。
    // 独立三维导出不应顺带生成封装库；只有目标格式需要把模型关联写入库时，才保留封装阶段。
    plan.enableFootprint = (options.exportFootprint && options.targetFormat != TargetEdaFormat::Orcad) ||
                           (combinedTarget && options.exportSymbol) || (embeddedModelTarget && options.exportModel3D);
    // 目标格式没有经过本项目验证的原生模型关联时，仍输出独立模型文件并保留诊断。
    plan.enableModel3D = options.exportModel3D;
    const bool localLibrary = !prebuiltFootprintIds.isEmpty() && plan.enableFootprint &&
                              std::all_of(componentIds.cbegin(), componentIds.cend(), [&](const auto& id) {
                                  return prebuiltFootprintIds.contains(id) || prebuiltSymbolIds.contains(id);
                              });  ///< 全本地批次不允许把任务编号交给在线模型下载器。
    plan.runExternalModel3DStage =
        plan.enableModel3D && !localLibrary && options.targetFormat != TargetEdaFormat::Altium &&
        options.targetFormat != TargetEdaFormat::Allegro && options.targetFormat != TargetEdaFormat::LibrePcb &&
        options.targetFormat != TargetEdaFormat::Horizon;
    plan.enablePreview = options.exportPreviewImages;
    plan.enableDatasheet = options.exportDatasheet;

    // Eagle 和 CADSTAR 在同时选择符号、封装时才写入完整组合库；仅封装导出不应无条件要求符号缓存。
    const bool needsSymbolData =
        plan.enableSymbol || (combinedTarget && options.exportSymbol);  ///< 批次是否启用符号导出。
    const bool needsFootprintData = (options.exportFootprint && options.targetFormat != TargetEdaFormat::Orcad) ||
                                    (embeddedModelTarget && options.exportModel3D);  ///< 批次是否启用封装导出。
    for (const QString& componentId : componentIds) {  ///< 当前评估的元器件编号。
        const auto it = cachedData.constFind(componentId);  ///< 当前元器件缓存迭代器。
        const auto& component =
            it == cachedData.cend() ? QSharedPointer<ComponentData>() : it.value();  ///< 当前元器件缓存数据。
        const bool hasPrebuiltSymbol = prebuiltSymbolIds.contains(componentId);  ///< 是否已有预构建符号 IR。
        const bool hasPrebuiltFootprint = prebuiltFootprintIds.contains(componentId);  ///< 是否已有预构建封装 IR。
        // 条目按真实 IR 类型参与阶段，不得要求纯封装条目同时具备符号。
        const bool hasSymbolIr = hasPrebuiltSymbol || (component && component->symbolData());  ///< 是否有符号产物。
        const bool hasFootprintIr =
            hasPrebuiltFootprint || (component && component->footprintData());  ///< 是否有封装产物。
        // 本地任务 ID 不符合 LCSC 校验时，凭预构建 IR 仍视为有效条目。
        const bool entryReady =
            hasPrebuiltSymbol || hasPrebuiltFootprint || (component && component->isValid());  ///< 条目是否可导出。
        // 启用符号的批次接受「有符号」或「仅封装（符号阶段跳过）」条目。
        const bool symbolReady = !needsSymbolData || hasSymbolIr || hasFootprintIr;
        const bool footprintReady = !needsFootprintData || hasFootprintIr || hasSymbolIr;
        if (entryReady && symbolReady && footprintReady) {
            plan.exportableComponentIds.append(componentId);
        } else {
            plan.missingDataComponentIds.append(componentId);
        }
    }
    return plan;
}

}  // namespace EasyKiConverter
