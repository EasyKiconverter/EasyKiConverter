#pragma once

#include "ExportProgress.h"
#include "ExportTypeStage.h"
#include "TempFileManager.h"
#include "core/ir/ComponentIR.h"
#include "core/ir/FootprintIR.h"
#include "core/ir/SymbolIR.h"

#include <QThread>

namespace EasyKiConverter {

class INetworkClient;

/**
 * @brief 封装库导出阶段
 *
 * 继承自 ExportTypeStage，但覆盖 start() 方法以实现库级别的合并导出。
 *
 * 目录结构:
 *   <outputPath>/
 *   └── <libName>.pretty/   ← 封装库目录（包含所有.kicad_mod文件）
 *       ├── Package1.kicad_mod
 *       ├── Package2.kicad_mod
 *       └── ...
 *
 * 工作流程（库级别）:
 * 1. start() 被调用时，聚合所有元器件的封装数据
 * 2. 在临时目录创建封装库目录
 * 3. 调用 ExporterFootprint::exportFootprintLibrary() 一次性导出所有封装
 * 4. 导出成功: 通过 TempFileManager 提交并保留旧版本备份
 * 5. 导出失败/取消: 回滚临时目录
 *
 * 注意：此阶段不使用 worker 池模式，而是在工作线程中同步完成所有导出。
 *      为保持类可实例化，提供了 createWorker() 和 startWorker() 的空实现。
 */
class FootprintExportStage : public ExportTypeStage {
    Q_OBJECT

public:
    /**
     * @brief 构造函数
     * @param parent 父对象指针
     * @param networkClient 可选的模型下载客户端，由调用方持有至阶段结束。
     */
    explicit FootprintExportStage(QObject* parent = nullptr, INetworkClient* networkClient = nullptr);

    /**
     * @brief 析构函数
     */
    ~FootprintExportStage() override;

    /**
     * @brief 设置导出选项
     * @param options 导出选项配置
     */
    void setOptions(const ExportOptions& options) {
        m_options = options;
    }

    /**
     * @brief 接收本次导出共用的 Altium 封装名称。
     * @param names 元器件编号到实际库封装名称的映射。
     */
    void setAltiumFootprintNames(const QMap<QString, QString>& names) {
        m_altiumFootprintNames = names;
    }

    /**
     * @brief 设置按元器件编号预构建的符号 IR。
     * @details 命中条目在组合库符号收集时跳过 SymbolData→IR 转换，直接作为导出器输入；
     *          用于库格式导入链路的 IR 直通。
     * @param irs 元器件编号到预构建符号 IR 的映射。
     */
    void setPrebuiltSymbolIrs(const QMap<QString, IR::SymbolComponentIR>& irs) {
        m_prebuiltSymbolIrs = irs;
    }

    /**
     * @brief 设置按元器件编号预构建的封装 IR。
     * @details 命中条目跳过 FootprintData→IR 转换，直接作为导出器输入。
     * @param irs 元器件编号到预构建封装 IR 的映射。
     */
    void setPrebuiltFootprintIrs(const QMap<QString, IR::FootprintComponentIR>& irs) {
        m_prebuiltFootprintIrs = irs;
    }

    /**
     * @brief 传入由来源库显式指定的器件关联。
     * @param components 内部任务编号到完整器件的映射。
     */
    void setPrebuiltComponents(const QMap<QString, IR::ComponentIR>& components) {
        m_prebuiltComponents = components;
    }

    /**
     * @brief 开始封装库导出
     * @param componentIds 需要导出的元器件ID列表
     * @param cachedData 预加载的元器件数据（key: componentId, value: ComponentData）
     *
     * 覆盖基类方法，实现库级别的合并导出。
     * 不使用 worker 池，而是在工作线程中同步完成。
     */
    void start(const QStringList& componentIds,
               const QMap<QString, QSharedPointer<ComponentData>>& cachedData) override;

    /**
     * @brief 取消导出
     */
    void cancel() override;

    bool waitForFinished(int timeoutMs = 5000) override;

signals:
    /**
     * @brief 通知 Altium 封装中嵌入的 3D 模型结果
     * @param componentId 元器件编号
     * @param status 3D 模型嵌入状态
     */
    void embeddedModel3DStatusChanged(const QString& componentId, const ExportItemStatus& status);

protected:
    // 以下方法覆盖基类纯虚函数，但在此实现中不使用
    QObject* createWorker() override {
        return nullptr;
    }

    void startWorker(QObject*, const QString&, const QSharedPointer<ComponentData>&) override {}

private:
    /**
     * @brief 在工作线程中执行库级别的导出
     */
    void doLibraryExport(const QStringList& componentIds,
                         const QMap<QString, QSharedPointer<ComponentData>>& cachedData);

    INetworkClient* m_networkClient;  ///< 封装模型下载客户端，空指针使用默认网络服务。
    struct ExportOptions m_options;  ///< 导出选项（库级别）
    QMap<QString, QString> m_altiumFootprintNames;  ///< 批次内 SchLib 与 PcbLib 共用的名称分配。
    QMap<QString, IR::SymbolComponentIR> m_prebuiltSymbolIrs;  ///< 预构建符号 IR 映射，命中时跳过 toSymbolIR。
    QMap<QString, IR::ComponentIR> m_prebuiltComponents;  ///< 保留器件级名称与属性。
    QMap<QString, IR::FootprintComponentIR> m_prebuiltFootprintIrs;  ///< 预构建封装 IR 映射，命中时跳过 toFootprintIR。
    TempFileManager m_tempManager;  ///< 临时文件管理器
    QThread* m_workerThread = nullptr;  ///< 工作线程指针
};

}  // namespace EasyKiConverter
