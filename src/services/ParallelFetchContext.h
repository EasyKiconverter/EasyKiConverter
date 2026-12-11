#ifndef PARALLELFETCHCONTEXT_H
#define PARALLELFETCHCONTEXT_H

#include "core/network/INetworkClient.h"

#include <QList>
#include <QMap>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QString>

namespace EasyKiConverter {

class ComponentData;

class ParallelFetchContext : public QObject {
    Q_OBJECT
public:
    /**
     * @brief 创建并行获取状态上下文。
     * @param parent Qt 对象父级，可为空
     */
    explicit ParallelFetchContext(QObject* parent = nullptr);
    /**
     * @brief 销毁并行获取状态上下文。
     */
    ~ParallelFetchContext() override;

    /**
     * @brief 开始一轮并行获取。
     * @param totalCount 预期获取的元器件数量
     */
    void start(int totalCount);
    /**
     * @brief 记录一个元器件获取成功。
     * @param componentId 元器件编号
     * @param data 获取到的元器件数据
     */
    void markCompleted(const QString& componentId, const ComponentData& data);
    /**
     * @brief 记录一个元器件获取失败。
     * @param componentId 元器件编号
     * @param error 失败原因
     */
    void markFailed(const QString& componentId, const QString& error);

    /**
     * @brief 保存当前器件的结构化网络失败诊断。
     * @param componentId 元器件编号。
     * @param diagnostic 网络诊断信息。
     */
    void recordNetworkDiagnostic(const QString& componentId, const NetworkDiagnostic& diagnostic);

    /**
     * @brief 获取当前批次的网络失败诊断。
     * @return 按器件编号索引的诊断。
     */
    QMap<QString, NetworkDiagnostic> networkDiagnostics() const;

    /**
     * @brief 判断本轮获取是否已全部完成。
     */
    bool isAllDone() const;
    /**
     * @brief 返回已完成的元器件数量。
     */
    int completedCount() const;
    /**
     * @brief 返回本轮预期获取的元器件数量。
     */
    int totalCount() const;
    /**
     * @brief 返回已成功收集的元器件数据。
     */
    QList<ComponentData> collectedData() const;
    /**
     * @brief 返回元器件编号到失败原因的映射。
     */
    QMap<QString, QString> failedComponents() const;

signals:
    void allCompleted(const QList<ComponentData>& data);

private:
    /**
     * @brief 在状态更新后检查并发出全部完成信号。
     */
    void checkCompletion();

private:
    QMap<QString, ComponentData> m_collectedData;  ///< 按元器件编号保存成功获取的数据。
    QMap<QString, QString> m_failedComponents;  ///< 按元器件编号保存失败原因。
    QMap<QString, NetworkDiagnostic> m_networkDiagnostics;  ///< 按元器件编号保存网络诊断。
    QSet<QString> m_finishedComponents;  ///< 已完成成功或失败处理的元器件编号集合。
    int m_totalCount;  ///< 当前批次预期获取的元器件数量。
    int m_completedCount;  ///< 当前批次已完成处理的元器件数量。
    bool m_isAllDone;  ///< 当前批次是否已经全部完成。
    mutable QMutex m_mutex;  ///< 保护并行获取状态的互斥锁。
};

}  // namespace EasyKiConverter

#endif  // PARALLELFETCHCONTEXT_H
