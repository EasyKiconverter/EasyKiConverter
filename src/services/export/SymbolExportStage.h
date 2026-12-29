#pragma once

#include "ExportProgress.h"
#include "ExportTypeStage.h"
#include "TempFileManager.h"
#include "core/ir/ComponentIR.h"
#include "core/ir/FootprintIR.h"
#include "core/ir/SymbolIR.h"

#include <QMap>
#include <QThread>

namespace EasyKiConverter {

/**
 * @brief 符号库导出阶段
 *
 * 继承自 ExportTypeStage，但覆盖 start() 方法以实现库级别的合并导出。
 *
 * 目录结构:
 *   <outputPath>/
 *   ├── <libName>.kicad_sym  ← 符号库文件（合并所有符号）
 *   └── .tmp/                ← 临时文件（导出完成后自动清理）
 *
 * 工作流程（库级别）:
 * 1. start() 被调用时，聚合所有元器件的符号数据
 * 2. 在临时目录创建符号库文件
 * 3. 调用 ExporterSymbol::exportSymbolLibrary() 一次性导出所有符号
 * 4. 导出成功: 通过 TempFileManager 提交并保留旧版本备份
 * 5. 导出失败/取消: 回滚临时文件
 *
 * 注意：此阶段不使用 worker 池模式，而是在工作线程中同步完成所有导出。
 *      为保持类可实例化，提供了 createWorker() 和 startWorker() 的空实现。
 */
class SymbolExportStage : public ExportTypeStage {
    Q_OBJECT

public:
    /**
     * @brief 构造函数
     * @param parent 父对象指针
     */
    explicit SymbolExportStage(QObject* parent = nullptr);

    /**
     * @brief 析构函数
     */
    ~SymbolExportStage() override;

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
     * @details 命中条目将跳过 SymbolData→IR 转换，直接作为导出器输入；
     *          用于库格式导入链路的 IR 直通，避免无 EasyEDA 形状数据时失败。
     * @param irs 元器件编号到预构建符号 IR 的映射。
     */
    void setPrebuiltSymbolIrs(const QMap<QString, IR::SymbolComponentIR>& irs) {
        m_prebuiltSymbolIrs = irs;
    }

    /**
     * @brief 设置按元器件编号预构建的封装 IR，用于识别纯封装条目并跳过符号阶段。
     * @param irs 元器件编号到预构建封装 IR 的映射。
     */
    void setPrebuiltFootprintIrs(const QMap<QString, IR::FootprintComponentIR>& irs) {
        m_prebuiltFootprintIrs = irs;
    }

    /**
     * @brief 传入用于识别共享符号的来源器件。
     * @param components 按任务键索引的完整器件。
     */
    void setPrebuiltComponents(const QMap<QString, IR::ComponentIR>& components) {
        m_prebuiltComponents = components;
    }

    /**
     * @brief 开始符号库导出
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

    struct ExportOptions m_options;  ///< 导出选项（库级别）
    QMap<QString, QString> m_altiumFootprintNames;  ///< 批次内 SchLib 与 PcbLib 共用的名称分配。
    QMap<QString, IR::ComponentIR> m_prebuiltComponents;  ///< 来源库声明的器件关联。
    QMap<QString, IR::SymbolComponentIR> m_prebuiltSymbolIrs;  ///< 预构建符号 IR 映射，命中时跳过 toSymbolIR。
    QMap<QString, IR::FootprintComponentIR> m_prebuiltFootprintIrs;  ///< 预构建封装 IR 映射，用于识别纯封装条目。
    TempFileManager m_tempManager;  ///< 临时文件管理器
    QThread* m_workerThread = nullptr;  ///< 工作线程指针
};

}  // namespace EasyKiConverter

// 我草了老铁，我感觉我的傻福朋友最近有点开智了，
// 每当深夜就开始跟我讨论人生的意义到底是什么，
// 我们每天日复一日的过着单调的生活，
// 一年到底是过了365天还是把一天过了365遍。
// 我说朋友，重复一天的生活有什么不好的，
// 我怎么感觉每天都有不同的报应在等着我。
// 之前有人跟我说我这辈子也就这样了，
// 我说谢谢你呀，我的生活真的不会变得更糟糕了吗？
// 但是我仔细回味回味感觉有些不对。
// 为什么我平时傻福一样的朋友只会在晚上刷新出这些有哲理的问题，
// 朋友你要是再在你看完新玩家招募动画以后，
// 在贤者时间跟我聊这些问题！
// 我就会在地球online把你下载到本地，
// 狠狠的击破你的弱点！
// 咕咕嘎嘎！！！
