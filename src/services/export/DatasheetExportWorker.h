#pragma once

#include "ExportProgress.h"
#include "IExportWorker.h"

#include <QObject>
#include <QRunnable>
#include <QSharedPointer>
#include <QString>

#include <atomic>
#include <cstdint>

namespace EasyKiConverter {

class ComponentData;

/**
 * @brief 数据手册导出Worker
 *
 * 在线程池中执行单个元器件的数据手册导出任务。
 * 负责将元器件的数据手册PDF复制到输出目录。
 */
class DatasheetExportWorker : public QObject, public QRunnable, public IExportWorker {
    Q_OBJECT

public:
    DatasheetExportWorker();

    /**
     * @brief 设置导出所需的数据
     * @param componentId 元器件ID
     * @param data 预加载的元器件数据
     * @param options 导出选项
     */
    void setData(const QString& componentId,
                 const QSharedPointer<ComponentData>& data,
                 const ExportOptions& options) override;

    /**
     * @brief 设置临时文件路径
     * @param tempPath 临时文件路径（写入位置）
     */
    void setTempPath(const QString& tempPath) {
        m_tempPath = tempPath;
    }

    /**
     * @brief 执行数据手册导出任务
     *
     * 在线程池中被调用，执行实际的导出逻辑:
     * 1. 检查数据手册数据是否可用
     * 2. 创建输出目录
     * 3. 复制数据手册PDF到目标位置
     * 4. 发射completed信号
     */
    void run() override;

    /**
     * @brief 请求取消导出任务
     */
    void cancel() override;

    /**
     * @brief 获取元器件ID
     */
    QString componentId() const override {
        return m_componentId;
    }

    /**
     * @brief 判断本次导出是否使用磁盘缓存。
     * @return 使用缓存时返回 true。
     */
    bool usedCachedSource() const {
        return m_usedCachedSource.load();
    }

    /**
     * @brief 设置导出选项
     * @param options 本次导出配置。
     */
    void setOptions(const ExportOptions& options);

    /**
     * @brief 取得当前工作线程的受控失败分类。
     * @return 当前失败发生的操作。
     */
    ExportItemStatus::Failure failure() const {
        return m_failure;
    }

    /**
     * @brief 仅在下载失败时返回可持久化的网络字段，不改变 CLI 结果分类。
     * @return 失败诊断对应的网络状态。
     */
    const ExportItemStatus& downloadFailure() const {
        return m_downloadFailure;
    }

signals:
    /**
     * @brief 导出完成信号
     * @param componentId 元器件ID
     * @param success 是否成功
     * @param error 错误信息（成功时为空）
     */
    void completed(const QString& componentId, bool success, const QString& error);

private:
    ExportItemStatus m_downloadFailure;  ///< 只保存失败请求的状态、重试和取消信息。
    ExportItemStatus::Failure m_failure = ExportItemStatus::Failure::Export;  ///< 仅供完成回调读取的失败来源。
    QString m_componentId;  ///< 元器件ID
    QString m_tempPath;  ///< 临时文件路径
    QSharedPointer<ComponentData> m_data;  ///< 预加载的元器件数据
    ExportOptions m_options;  ///< 导出选项
    uint64_t m_cacheGeneration = 0;  ///< 接收任务数据时捕获的缓存代次
    std::atomic<bool> m_cancelled{false};  ///< 取消标志
    std::atomic<bool> m_usedCachedSource{false};  ///< 是否读取了有效的数据手册缓存。
};

}  // namespace EasyKiConverter
