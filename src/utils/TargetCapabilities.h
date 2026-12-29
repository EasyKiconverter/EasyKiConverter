#pragma once

#include "../services/export/ExportProgress.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace EasyKiConverter {

/**
 * @brief 描述目标格式及当前已接入的导出能力。
 * @details 实验性状态不代表目标 EDA 已经过实机兼容性验证。
 */
struct TargetCapability {
    QString id;  ///< 稳定目标标识。
    TargetEdaFormat format = TargetEdaFormat::KiCad;  ///< 导出服务使用的目标枚举。
    bool publiclyVisible = false;  ///< 是否属于 GUI 中公开的目标。
    bool footprint = false;  ///< 是否具有封装导出入口。
    bool embeddedModel = false;  ///< 模型是否通过封装库嵌入。
    bool model3D = false;  ///< 是否声明支持三维模型产物。
    QStringList modelFormats;  ///< CLI 可选择的模型格式。
    QStringList writeModes;  ///< CLI 可使用的库写入模式。
};

/**
 * @brief 返回目标格式能力表。
 * @return 按稳定顺序排列的目标描述。
 */
inline QList<TargetCapability> targetCapabilities() {
    const QStringList standalone = {
        QStringLiteral("wrl"), QStringLiteral("step"), QStringLiteral("both")};  ///< 独立模型格式。
    const QStringList embedded = {QStringLiteral("step")};  ///< 嵌入式模型格式。
    const QStringList overwrite = {QStringLiteral("overwrite")};  ///< 完整重写模式。
    const QStringList kicad = {
        QStringLiteral("overwrite"), QStringLiteral("append"), QStringLiteral("update")};  ///< KiCad 写入模式。
    // 三维能力按格式声明：embeddedModel 表示写入库内，否则输出独立模型文件。
    return {{QStringLiteral("kicad"), TargetEdaFormat::KiCad, true, true, false, true, standalone, kicad},
            {QStringLiteral("altium"),
             TargetEdaFormat::Altium,
             true,
             true,
             true,
             true,
             embedded,
             {QStringLiteral("overwrite"), QStringLiteral("append")}},
            {QStringLiteral("xpedition"), TargetEdaFormat::Xpedition, false, true, false, true, standalone, overwrite},
            {QStringLiteral("allegro"), TargetEdaFormat::Allegro, false, true, true, true, embedded, overwrite},
            {QStringLiteral("pads"), TargetEdaFormat::Pads, false, true, false, true, standalone, overwrite},
            {QStringLiteral("eagle"), TargetEdaFormat::Eagle, false, true, false, true, standalone, overwrite},
            {QStringLiteral("pcad"), TargetEdaFormat::Pcad, false, true, false, true, standalone, overwrite},
            {QStringLiteral("cadstar"), TargetEdaFormat::Cadstar, false, true, false, true, standalone, overwrite},
            {QStringLiteral("orcad"), TargetEdaFormat::Orcad, false, false, false, true, standalone, overwrite},
            {QStringLiteral("librepcb"), TargetEdaFormat::LibrePcb, true, true, true, true, embedded, overwrite},
            {QStringLiteral("horizon"), TargetEdaFormat::Horizon, true, true, true, true, embedded, overwrite}};
}

/**
 * @brief 按目标标识查找能力描述。
 * @param id 已规范化的目标标识。
 * @param result 接收匹配的描述，可为空。
 * @return 存在该目标时返回 true。
 */
inline bool findTargetCapability(const QString& id, TargetCapability* result = nullptr) {
    const auto targets = targetCapabilities();  ///< 可查询的目标列表。
    for (const auto& target : targets) {
        if (target.id == id) {
            if (result)
                *result = target;
            return true;
        }
    }
    return false;
}

/**
 * @brief 判断导出目标是否支持指定的写入模式。
 * @param format 导出目标枚举。
 * @param mode 共享能力表中的写入模式名称。
 */
inline bool supportsWriteMode(TargetEdaFormat format, const QString& mode) {
    for (const auto& target : targetCapabilities()) {  // 当前目标的写入能力。
        if (target.format == format)
            return target.writeModes.contains(mode);
    }
    return false;
}

}  // namespace EasyKiConverter
