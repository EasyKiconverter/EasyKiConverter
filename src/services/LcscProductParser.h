#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <optional>

namespace EasyKiConverter {

/**
 * @brief LCSC 产品响应中的可用信息。
 * @details 只保留当前服务需要的制造商料号、数据手册地址、元件描述和预览图地址，避免业务层依赖原始 JSON 结构。
 */
struct LcscProductInfo {
    QString manufacturerPart;  ///< 制造商料号。
    QString datasheetUrl;  ///< 数据手册下载地址。
    QString description;  ///< 英文元件描述（LCSC 产品详情页面的 JSON-LD 描述）。
    QString category;  ///< 英文元件分类（JSON-LD category，如 `Resistors/Chip Resistor - Surface Mount`）。
    QStringList imageUrls;  ///< 规范化后的预览图地址列表。
};

/**
 * @brief 解析 LCSC 产品搜索响应。
 * @details 仅接受与请求元件编号精确匹配的产品，避免搜索结果顺序变化时误用其他元件的图片。
 */
class LcscProductParser final {
public:
    /**
     * @brief 从产品搜索响应中提取精确匹配的产品信息。
     * @param componentId 请求中的元件编号
     * @param responseJson API 返回的 JSON 字节串
     * @return 匹配成功时返回产品媒体信息，否则返回空值
     */
    static std::optional<LcscProductInfo> parse(const QString& componentId, const QByteArray& responseJson);

    /**
     * @brief 从 LCSC 产品详情页面 HTML 中提取 JSON-LD 产品信息。
     * @details 页面内嵌 `application/ld+json` 的 Product 结构，包含英文元件描述
     *          （规格短语串，如 `10kΩ 63mW Thick Film Resistor ±1% 0402 ... RoHS`）。
     * @param html 产品详情页面 HTML 字节串
     * @return 解析到 Product 结构时返回产品信息，否则返回空值
     */
    static std::optional<LcscProductInfo> parseProductPage(const QByteArray& html);
};

}  // namespace EasyKiConverter
