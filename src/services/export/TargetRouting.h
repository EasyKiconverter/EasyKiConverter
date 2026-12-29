#pragma once

namespace EasyKiConverter {

/**
 * @brief 支持的目标 EDA 格式枚举
 * @details 用于指定导出文件的目标 EDA 工具格式。
 *          枚举值用于持久化存储和 UI 下拉索引，从 0 递增。
 */
enum class TargetEdaFormat {
    KiCad = 0,  ///< KiCad 格式（默认）
    Altium = 1,  ///< Altium Designer 格式
    Xpedition = 2,  ///< Xpedition ASCII 库格式
    Allegro = 3,  ///< Allegro 符号、封装和三维语义 Import Package
    Pads = 4,  ///< PADS Parts Library ASCII 符号、器件关联和 PCB Decal
    Eagle = 5,  ///< Eagle XML 组合库（符号、封装和器件关联）
    Pcad = 6,  ///< P-CAD ASCII 符号库、器件库和 PCB 库
    Cadstar = 7,  ///< CADSTAR ASCII combined symbol and package library
    Orcad = 8,  ///< OrCAD Capture XML symbol library
    LibrePcb = 9,  ///< LibrePCB 2 native library
    Horizon = 10  ///< Horizon EDA Pool source library
};

/**
 * @brief 本地库的物理输出结构，独立于是否在 GUI 公开。
 */
enum class LibraryLayout {
    Separate,  ///< 分别生成符号与封装库。
    Combined,  ///< 单一库承载器件及其关联。
    SymbolOnly  ///< 不写 PCB 封装。
};

/**
 * @brief 本地模型快照的交付方式，不能由在线下载能力推断。
 */
enum class LocalModelMode {
    Unsupported,  ///< 目标没有本地模型写入路径。
    ExternalFiles,  ///< 模型作为库目录内的独立文件。
    EmbeddedStep  ///< STEP 随封装事务提交。
};

/**
 * @brief 由目标决定的路由和有限能力，未声明路径不得启用。
 */
struct TargetRouting {
    LibraryLayout layout;  ///< 库的物理结构。
    LocalModelMode models;  ///< 本地模型交付方式。
    bool multipart;  ///< 是否具有多单元表达路径。
    bool retry;  ///< 是否允许保留已有库的部分重试。

    /**
     * @brief 是否由封装阶段统一处理符号和器件。
     */
    constexpr bool combined() const {
        return layout == LibraryLayout::Combined;
    }

    /**
     * @brief 是否将 STEP 作为封装数据的一部分写出。
     */
    constexpr bool embedded() const {
        return models == LocalModelMode::EmbeddedStep;
    }

    /**
     * @brief 是否存在实际封装写入路径。
     */
    constexpr bool footprint() const {
        return layout != LibraryLayout::SymbolOnly;
    }
};

/**
 * @brief 在 GUI、CLI 和导出阶段共用一个目标路由表。
 * @param format 已解析的目标枚举。
 */
constexpr TargetRouting targetRouting(TargetEdaFormat format) {
    using Layout = LibraryLayout;
    using Models = LocalModelMode;
    // 每种路由仅声明已实现的输出结构，不承诺任意来源均可转换。
    switch (format) {
        case TargetEdaFormat::KiCad:
            return {Layout::Separate, Models::ExternalFiles, true, true};
        case TargetEdaFormat::Altium:
            return {Layout::Separate, Models::EmbeddedStep, true, true};
        case TargetEdaFormat::Xpedition:
        case TargetEdaFormat::Pads:
        case TargetEdaFormat::Pcad:
            return {Layout::Separate, Models::Unsupported, true, false};
        case TargetEdaFormat::Allegro:
        case TargetEdaFormat::Horizon:
            return {Layout::Combined, Models::EmbeddedStep, true, false};
        case TargetEdaFormat::Eagle:
            return {Layout::Combined, Models::Unsupported, true, false};
        case TargetEdaFormat::Cadstar:
            return {Layout::Combined, Models::Unsupported, false, false};
        case TargetEdaFormat::LibrePcb:
            return {Layout::Combined, Models::EmbeddedStep, false, false};
        case TargetEdaFormat::Orcad:
            return {Layout::SymbolOnly, Models::Unsupported, false, false};
    }
    return {Layout::SymbolOnly, Models::Unsupported, false, false};
}

}  // namespace EasyKiConverter
