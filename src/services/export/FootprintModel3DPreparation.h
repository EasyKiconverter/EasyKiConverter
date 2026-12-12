#ifndef FOOTPRINTMODEL3DPREPARATION_H
#define FOOTPRINTMODEL3DPREPARATION_H

#include <QSharedPointer>
#include <QString>

#include <cstdint>

namespace EasyKiConverter {

class ComponentData;
class FootprintData;
class INetworkClient;
struct ExportItemStatus;

namespace FootprintModel3DPreparation {

/**
 * @brief 准备封装导出所需的 STEP 模型和坐标偏移。
 * @param footprint 待更新的封装数据
 * @param componentData 已获取的元器件数据
 * @param componentId 元器件编号，用于日志和 CAD 缓存回退
 * @param generation 当前缓存代次
 * @param usedCache 可选输出，指示模型准备是否使用了缓存。
 * @param modelStatus 当前器件的嵌入模型状态，仅补充 STEP 下载失败的数值诊断。
 * @param networkClient 可选的下载客户端，空指针使用默认网络服务。
 */
void prepare(FootprintData& footprint,
             const QSharedPointer<ComponentData>& componentData,
             const QString& componentId,
             uint64_t generation,
             bool* usedCache = nullptr,
             ExportItemStatus* modelStatus = nullptr,
             INetworkClient* networkClient = nullptr);

}  // namespace FootprintModel3DPreparation
}  // namespace EasyKiConverter

#endif  // FOOTPRINTMODEL3DPREPARATION_H
