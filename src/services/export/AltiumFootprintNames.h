#pragma once

#include <QMap>
#include <QSharedPointer>
#include <QStringList>

namespace EasyKiConverter {

class ComponentData;

/**
 * @brief 为 SchLib 和 PcbLib 计算同一组封装名称。
 * @param componentIds 本次导出的元器件编号，按导出顺序排列。
 * @param cachedData 预加载的元器件数据。
 * @param embedStep 是否需要嵌入 STEP 模型。
 * @return 按元器件编号查找最终封装名称的映射。
 */
QMap<QString, QString> altiumFootprintNames(const QStringList& componentIds,
                                            const QMap<QString, QSharedPointer<ComponentData>>& cachedData,
                                            bool embedStep);

}  // namespace EasyKiConverter
