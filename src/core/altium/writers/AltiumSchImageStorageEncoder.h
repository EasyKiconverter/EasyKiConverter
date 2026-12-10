#pragma once

#include "models/AltiumSchComponent.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QStringList>

namespace EasyKiConverter {

/**
 * @brief 编码 SchLib 的嵌入图片 Storage 流。
 * @details 负责图片压缩、Storage 条目校验和流内条目拼接，不负责 OLE 存储区写入。
 *          Storage 条目的帧格式由 encodeEntries 独占；模型编码与追加合并共用同一实现。
 */
class AltiumSchImageStorageEncoder {
public:
    /**
     * @brief Storage 流中的单个图片条目
     */
    struct StorageImageEntry {
        QString name;  ///< Storage 条目文件名。
        QByteArray compressedData;  ///< 压缩后的图片数据（已去除 qCompress 的四字节长度头）。
    };

    /**
     * @brief 收集组件中有效嵌入图片的 Storage 条目（压缩数据已去除 Qt 长度头）。
     * @param components 待扫描嵌入图片的组件列表
     * @param imageNames 图片对象到 Storage 文件名的映射
     * @return 待编码的 Storage 条目列表；无效图片由调用方通过 encodeEntries 诊断
     */
    static QList<StorageImageEntry> collectEntries(const QList<AltiumSchComponent>& components,
                                                   const QHash<const AltiumSchImage*, QString>& imageNames);

    /**
     * @brief 将组件中的有效嵌入图片编码为 Storage 流数据。
     * @param components 待读取嵌入图片的组件列表
     * @param imageNames 图片对象到 Storage 文件名的映射
     * @param diagnostics 输出非致命编码诊断
     * @return 可直接写入 Storage 流的二进制数据
     */
    static QByteArray encode(const QList<AltiumSchComponent>& components,
                             const QHash<const AltiumSchImage*, QString>& imageNames,
                             QStringList& diagnostics);

    /**
     * @brief 将已压缩的图片条目编码为 Storage 流数据。
     * @param entries Storage 条目列表（追加合并时包含既有库的原始条目）
     * @param diagnostics 输出非致命编码诊断
     * @return 可直接写入 Storage 流的二进制数据
     */
    static QByteArray encodeEntries(const QList<StorageImageEntry>& entries, QStringList& diagnostics);
};

}  // namespace EasyKiConverter
