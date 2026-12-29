#pragma once

#include "core/interfaces/IFootprintExporter.h"
#include "core/ir/FootprintIR.h"
#include "models/AltiumPcbComponent.h"
#include "writers/AltiumPcbLibWriter.h"

namespace EasyKiConverter {

/**
 * @brief Altium 封装导出器
 * @details 实现 IFootprintExporter 接口，将 FootprintComponentIR 转换为 Altium PcbLib 格式
 */
class ExporterAltiumFootprint : public IFootprintExporter {
public:
    /**
     * @brief 获取封装库文件扩展名
     * @return ".PcbLib"
     */
    QString libraryFileExtension() const override {
        return QStringLiteral(".PcbLib");
    }

    /**
     * @brief 输出是否为目录结构
     * @return false（Altium 封装库为单个 .PcbLib 文件）
     */
    bool isDirectoryOutput() const override {
        return false;
    }

    /**
     * @brief 获取最近一次 PcbLib 导出的非致命诊断
     */
    QStringList diagnostics() const override {
        return m_diagnostics;
    }

    /**
     * @brief 导出单个封装到 PcbLib 文件。
     * @param footprint 待导出的封装 IR。
     * @param filePath 输出文件路径。
     * @param model3DPath 可选的 STEP 文件路径。
     * @return 导出是否成功。
     */
    bool exportFootprint(const IR::FootprintComponentIR& footprint,
                         const QString& filePath,
                         const QString& model3DPath = QString()) override;

    /**
     * @brief 导出封装库（多个封装）。
     * @param footprints 待导出的封装列表。
     * @param libName 输出库名称。
     * @param filePath 输出文件路径。
     * @param preferWrl 是否优先使用 WRL 模型。
     * @param exportStep 是否导出 STEP 模型。
     * @param appendMode 是否在已有库上追加（仅单文件格式支持；目录格式由导出阶段合并）
     * @param updateMode 是否请求更新模式（替换已有封装；当前所有格式均不支持）
     * @param libraryDescription 库描述。
     * @param libraryKeywords 库关键词。
     * @param useAbsolutePaths 是否使用绝对模型路径。
     * @param model3DBaseDir 3D 模型基础目录。
     * @return 导出是否成功。
     */
    bool exportFootprintLibrary(const QList<IR::FootprintComponentIR>& footprints,
                                const QString& libName,
                                const QString& filePath,
                                bool preferWrl = true,
                                bool exportStep = false,
                                bool appendMode = false,
                                bool updateMode = false,
                                const QString& libraryDescription = QString(),
                                const QString& libraryKeywords = QString(),
                                bool useAbsolutePaths = false,
                                const QString& model3DBaseDir = QString()) override;

    /**
     * @brief 规范化内嵌 STEP 的 HEADER 段（ISO-10303-21）。
     * @details EasyEDA/SwSTEP 可声明 implementation_level '1' 与裸 AP214 schema，
     *          而数据段含 AP214 实体；Altium 按声明校验会拒渲染。改写为 OCCT 同形
     *          （'2;1' + 完整 AP214 标识符），只动首个 `DATA;` 之前的头部，
     *          description 原组保留，终止符 `;` 恰好一个。公开用于单测。
     * @param step STEP 原始字节。
     * @return 规范化后的字节；无 HEADER/DATA 边界或无可改字段时原样返回。
     */
    static QByteArray normalizeStepHeader(const QByteArray& step);

private:
    /**
     * @brief 将 FootprintComponentIR 转换为 AltiumPcbComponent。
     * @param data 封装组件 IR。
     * @param model3DPath 可选的 STEP 文件路径。
     * @return 转换后的 Altium 封装组件。
     * @param exportStep 是否使用封装中已加载的 STEP 数据。
     */
    AltiumPcbComponent convertFootprint(const IR::FootprintComponentIR& data,
                                        const QString& model3DPath,
                                        bool exportStep);

    /**
     * @brief 将 FootprintPadIR 转换为 AltiumPcbPad。
     * @param pad 封装焊盘 IR。
     * @return 转换后的 Altium 焊盘。
     */
    AltiumPcbPad convertPad(const IR::FootprintPadIR& pad);

    /**
     * @brief 将 FootprintTrackIR 转换为 AltiumPcbTrack。
     * @param track 封装走线 IR。
     * @return 转换后的 Altium 走线。
     */
    AltiumPcbTrack convertTrack(const IR::FootprintTrackIR& track);

    /**
     * @brief 将 FootprintCircleIR 转换为 AltiumPcbArc。
     * @param circle 封装圆形图元 IR。
     * @return 转换后的 Altium 圆弧。
     */
    AltiumPcbArc convertCircle(const IR::FootprintCircleIR& circle);

    /**
     * @brief 将 FootprintArcIR 转换为 AltiumPcbArc。
     * @param arc 封装圆弧图元 IR。
     * @return 转换后的 Altium 圆弧。
     */
    AltiumPcbArc convertArc(const IR::FootprintArcIR& arc);

    /**
     * @brief 将 FootprintRectangleIR 转换为 AltiumPcbFill。
     * @param rect 封装矩形图元 IR。
     * @return 转换后的 Altium 填充。
     */
    AltiumPcbFill convertRectangle(const IR::FootprintRectangleIR& rect);

    /**
     * @brief 将 FootprintTextIR 转换为 AltiumPcbText。
     * @param text 封装文本图元 IR。
     * @return 转换后的 Altium 文本。
     */
    AltiumPcbText convertText(const IR::FootprintTextIR& text);

    /**
     * @brief 将 FootprintRegionIR 转换为 AltiumPcbRegion。
     * @param region 封装区域图元 IR。
     * @return 转换后的 Altium 区域。
     */
    AltiumPcbRegion convertSolidRegion(const IR::FootprintRegionIR& region);

    /**
     * @brief 加载 STEP 文件数据。
     * @param stepPath STEP 文件路径。
     * @return 文件内容；打开失败时返回空数组。
     */
    QByteArray loadStepData(const QString& stepPath);

    /**
     * @brief 将封装图元坐标居中到原点附近。
     * @param component 待居中的 Altium 封装组件。
     */
    void centerComponent(AltiumPcbComponent& component);

    /**
     * @brief 从封装包围盒和 3D 模型生成 ComponentBody。
     * @param component 待生成 ComponentBody 的 Altium 封装组件。
     * @param explicitPlacement 来源是否已给出相对于封装原点的放置变换。
     */
    void generateComponentBody(AltiumPcbComponent& component, bool explicitPlacement);

    AltiumPcbLibWriter m_writer;  ///< Altium PcbLib 文件写入器。
    QStringList m_diagnostics;  ///< 最近一次导出的非致命诊断信息。
    bool m_convertFailed = false;  ///< 最近一次封装转换是否遇到不可恢复错误（如焊盘层无法映射）。
};

}  // namespace EasyKiConverter
