#include "AltiumFootprintNames.h"

#include "core/altium/utils/AltiumWriterUtils.h"
#include "models/ComponentData.h"

#include <QJsonObject>
#include <QSet>

namespace EasyKiConverter {

namespace {

struct FootprintVariant {
    QString name;  ///< 库中的最终封装名称。
    QJsonObject footprint;  ///< 封装几何和元数据的完整比较依据。
    QJsonObject model;  ///< 嵌入模型的来源和变换。
    QByteArray step;  ///< 已预加载的 STEP 原始数据。
};

/**
 * @brief 为同一名称的一种封装变体收集可比较的源数据。
 * @param component 对应的预加载元器件。
 * @param embedStep 是否比较嵌入的模型。
 * @return 包含几何及嵌入模型标识的封装变体。
 */
FootprintVariant footprintVariant(const ComponentData& component, bool embedStep) {
    const FootprintData& footprint = *component.footprintData();  ///< 当前组件的封装。
    FootprintVariant variant;  ///< 待比较的封装内容。
    variant.footprint = footprint.toJson();
    // 只保留实际导出的描述和封装几何，来源时间戳或画布显示状态不参与判重。
    variant.footprint.remove(QStringLiteral("info"));
    variant.footprint.remove(QStringLiteral("bbox"));
    variant.footprint.remove(QStringLiteral("object_visibilities"));
    variant.footprint.remove(QStringLiteral("validation_errors"));
    variant.footprint.insert(QStringLiteral("description"), footprint.info().description);
    if (embedStep) {
        Model3DData model = footprint.model3D();  ///< 封装模型的姿态和标识。
        const auto source = component.model3DData();  ///< 优先提供 STEP 的组件级模型。
        if (source) {
            if (!source->uuid().isEmpty()) {
                model.setUuid(source->uuid());
            }
            if (model.name().isEmpty()) {
                model.setName(source->name());
            }
        }
        if (model.name().isEmpty()) {
            model.setName(footprint.info().model3DName);
        }
        variant.model = model.toJson();
        variant.model.remove(QStringLiteral("raw_obj"));
        variant.model.remove(QStringLiteral("step"));
        variant.step = source && !source->step().isEmpty() ? source->step() : model.step();
    }
    return variant;
}

}  // namespace

QMap<QString, QString> altiumFootprintNames(const QStringList& componentIds,
                                            const QMap<QString, QSharedPointer<ComponentData>>& cachedData,
                                            bool embedStep) {
    QMap<QString, QString> names;  ///< 元器件编号对应的库封装名称。
    QMap<QString, QList<FootprintVariant>> variants;  ///< 每种原始名称下已经分配名称的变体。
    QSet<QString> usedNames;  ///< 用 Altium 大小写规则折叠后的已分配名称。
    for (const QString& id : componentIds) {
        const auto component = cachedData.value(id);  ///< 当前预加载元器件。
        if (names.contains(id) || !component || !component->footprintData()) {
            continue;
        }
        const QString baseName = AltiumWriterUtils::toAltiumLatin1(
            component->footprintData()->info().name.trimmed());  ///< 库名称编码后的原始封装名。
        if (baseName.isEmpty()) {
            continue;
        }
        auto& group = variants[baseName.toCaseFolded()];  ///< 同名封装变体。
        FootprintVariant candidate = footprintVariant(*component, embedStep);  ///< 当前封装的几何与模型。
        for (const FootprintVariant& existing : group) {
            if (existing.footprint == candidate.footprint && existing.model == candidate.model &&
                existing.step == candidate.step) {
                candidate.name = existing.name;
                break;
            }
        }
        if (candidate.name.isEmpty()) {
            candidate.name = baseName;
            if (usedNames.contains(candidate.name.toCaseFolded())) {
                const QString stem =
                    baseName + QLatin1Char('_') + AltiumWriterUtils::toAltiumLatin1(id);  ///< 异名变体的名称前缀。
                candidate.name = stem;
                for (int suffix = 2; usedNames.contains(candidate.name.toCaseFolded()); ++suffix) {
                    candidate.name = stem + QLatin1Char('_') + QString::number(suffix);
                }
            }
            usedNames.insert(candidate.name.toCaseFolded());
            group.append(candidate);
        }
        names.insert(id, candidate.name);
    }
    return names;
}

}  // namespace EasyKiConverter
