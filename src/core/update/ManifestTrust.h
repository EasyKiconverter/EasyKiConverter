/**
 * @file ManifestTrust.h
 * @brief 主程序和独立安装助手共同使用的只读发布信任边界。
 */
#pragma once

#include <cstdint>
#include <string>

namespace EasyKiConverter::UpdateTrust {

/**
 * @brief 验证原文签名、时效、发布顺序和唯一目标；不执行清单内容。
 * @param manifest 官方清单原始字节。
 * @param signature 单行标准 Base64 签名。
 * @param channel 当前更新通道。
 * @param target 目标展示版本。
 * @param platform 平台标识。
 * @param architecture 处理器架构。
 * @param distribution 分发类型。
 * @param filename 文件基本名。
 * @param size 文件长度。
 * @param digest 小写十六进制 SHA-256。
 * @param minimumSequence 当前通道的最低可接受序列。
 */
bool verify(const std::string& manifest,
            const std::string& signature,
            const std::string& channel,
            const std::string& target,
            const std::string& platform,
            const std::string& architecture,
            const std::string& distribution,
            const std::string& filename,
            std::uint64_t size,
            const std::string& digest,
            std::uint64_t minimumSequence);

/**
 * @brief 判断发布者证书是否在编译时信任列表内。
 * @param lowercaseHex 证书的 SHA-256 摘要。
 */
bool trustedPublisher(const std::string& lowercaseHex);

/**
 * @brief 检查通道是否有尚未撤销的发布密钥。
 * @param channel 通道标识。
 */
bool configured(const std::string& channel);

/**
 * @brief 仅允许未启用签名的已知通道由用户主动保存文件。
 * @param channel 通道标识。
 */
bool allowsManualDownload(const std::string& channel);

/** @brief 是否存在未撤销的 Authenticode 发布者证书。 */
bool publisherConfigured();

/**
 * @brief 根据平台和通道返回唯一的标准制品名称，不支持时返回空串。
 * @param channel 通道标识。
 * @param version 展示版本。
 * @param platform 平台标识。
 * @param architecture 处理器架构。
 * @param distribution 分发类型。
 */
std::string packageName(const std::string& channel,
                        const std::string& version,
                        const std::string& platform,
                        const std::string& architecture,
                        const std::string& distribution);
}  // namespace EasyKiConverter::UpdateTrust
