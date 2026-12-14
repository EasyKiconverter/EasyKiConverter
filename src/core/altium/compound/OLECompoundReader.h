#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>

namespace EasyKiConverter {

/**
 * @brief OLE 复合文档 V3 只读解析器
 * @details 解析 CFB/OLE Structured Storage 文件中的存储树、普通流和迷你流。
 *          该类只负责读取，不会修改输入文件，供 Altium 库校验和后续增量合并使用。
 *
 * 参考：[MS-CFB] Compound File Binary File Format。
 */
class OLECompoundReader {
public:
    /**
     * @brief 构造 OLE 复合文档只读解析器。
     */
    OLECompoundReader();

    /**
     * @brief 释放 OLE 复合文档解析器资源。
     */
    ~OLECompoundReader();

    /**
     * @brief 从文件加载 OLE 复合文档
     * @param filePath 输入文件路径
     * @return 文件格式有效且所有目录流可读取时返回 true
     */
    bool open(const QString& filePath);

    /**
     * @brief 获取读取过程中是否发生错误
     * @return true 表示最近一次打开失败
     */
    bool hasError() const;

    /**
     * @brief 获取最近一次错误说明
     * @return 错误说明；没有错误时为空
     */
    QString errorString() const;

    /**
     * @brief 获取文件中的全部流路径
     * @return 使用 / 分隔的、相对于 Root Entry 的流路径
     */
    QStringList streamPaths() const;

    /**
     * @brief 按父目录优先顺序返回全部存储路径，包括空目录。
     */
    const QStringList& storagePaths() const {
        return m_storagePaths;
    }

    /**
     * @brief 当前目录是否能由写入器重建且不遗漏扩展数据。
     */
    bool canRebuildDirectory() const {
        return m_opened && m_rebuildable;
    }

    /**
     * @brief 返回存储目录的创建和修改时间，保留原始 FILETIME 精度。
     * @param path 存储路径，空串代表根目录。
     */
    QPair<quint64, quint64> storageTimes(const QString& path) const {
        return m_storageTimes.value(path);
    }

    /**
     * @brief 判断指定流是否存在
     * @param streamPath 相对于 Root Entry 的流路径
     * @return 流存在时返回 true
     */
    bool containsStream(const QString& streamPath) const;

    /**
     * @brief 读取指定流
     * @param streamPath 相对于 Root Entry 的流路径
     * @param data 输出流数据
     * @return 流存在且 data 指针有效时返回 true
     */
    bool readStream(const QString& streamPath, QByteArray* data) const;

private:
    /**
     * @brief 清除当前解析状态和流索引。
     */
    void clear();

    /**
     * @brief 记录解析失败并回滚当前状态。
     * @param message 解析失败原因。
     * @return 始终返回 false。
     */
    bool fail(const QString& message);

    bool m_rebuildable = true;  ///< 目录中没有无法重建的扩展元数据或不可达条目。
    bool m_opened = false;  ///< 当前是否已经成功打开 OLE 容器。
    QString m_errorMessage;  ///< 最近一次解析错误信息。
    QHash<QString, QPair<quint64, quint64>> m_storageTimes;  ///< 原始目录创建及修改时间。
    QStringList m_storagePaths;  ///< 复合文档中的存储目录。
    QHash<QString, QByteArray> m_streams;  ///< 已建立索引的流路径及内容。
};

}  // namespace EasyKiConverter
