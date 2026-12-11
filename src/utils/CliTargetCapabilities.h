#pragma once

#include "../services/export/ExportProgress.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace EasyKiConverter {

/**
 * @brief 描述 CLI 能够调用的目标格式及当前已接入的导出能力。
 * @details 实验性状态不代表目标 EDA 已经过实机兼容性验证。
 */
struct CliTargetCapability {
    QString id;  ///< 稳定目标标识。
    TargetEdaFormat format = TargetEdaFormat::KiCad;  ///< 导出服务使用的目标枚举。
    bool publiclyVisible = false;  ///< 是否属于 GUI 中公开的目标。
    bool footprint = false;  ///< 是否具有封装导出入口。
    bool embeddedModel = false;  ///< 模型是否通过封装库嵌入。
    QStringList modelFormats;  ///< CLI 可选择的模型格式。
    QStringList writeModes;  ///< CLI 可使用的库写入模式。
};

/**
 * @brief 返回目标格式能力表。
 * @return 按稳定顺序排列的目标描述。
 */
inline QList<CliTargetCapability> cliTargetCapabilities() {
    const QStringList standalone = {
        QStringLiteral("wrl"), QStringLiteral("step"), QStringLiteral("both")};  ///< 独立模型格式。
    const QStringList embedded = {QStringLiteral("step")};  ///< 嵌入式模型格式。
    const QStringList overwrite = {QStringLiteral("overwrite")};  ///< 完整重写模式。
    const QStringList kicad = {
        QStringLiteral("overwrite"), QStringLiteral("append"), QStringLiteral("update")};  ///< KiCad 写入模式。
    return {{QStringLiteral("kicad"), TargetEdaFormat::KiCad, true, true, false, standalone, kicad},
            {QStringLiteral("altium"), TargetEdaFormat::Altium, true, true, true, embedded, overwrite},
            {QStringLiteral("xpedition"), TargetEdaFormat::Xpedition, false, true, false, standalone, overwrite},
            {QStringLiteral("allegro"), TargetEdaFormat::Allegro, false, true, true, embedded, overwrite},
            {QStringLiteral("pads"), TargetEdaFormat::Pads, false, true, false, standalone, overwrite},
            {QStringLiteral("eagle"), TargetEdaFormat::Eagle, false, true, false, standalone, overwrite},
            {QStringLiteral("pcad"), TargetEdaFormat::Pcad, false, true, false, standalone, overwrite},
            {QStringLiteral("cadstar"), TargetEdaFormat::Cadstar, false, true, false, standalone, overwrite},
            {QStringLiteral("orcad"), TargetEdaFormat::Orcad, false, false, false, standalone, overwrite},
            {QStringLiteral("librepcb"), TargetEdaFormat::LibrePcb, true, true, true, embedded, overwrite},
            {QStringLiteral("horizon"), TargetEdaFormat::Horizon, true, true, true, embedded, overwrite}};
}

/**
 * @brief 按目标标识查找能力描述。
 * @param id 已规范化的目标标识。
 * @param result 接收匹配的描述，可为空。
 * @return 存在该目标时返回 true。
 */
inline bool findCliTargetCapability(const QString& id, CliTargetCapability* result = nullptr) {
    const auto targets = cliTargetCapabilities();  ///< 可查询的目标列表。
    for (const auto& target : targets) {
        if (target.id == id) {
            if (result)
                *result = target;
            return true;
        }
    }
    return false;
}

}  // namespace EasyKiConverter
