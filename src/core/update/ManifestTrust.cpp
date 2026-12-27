/**
 * @file ManifestTrust.cpp
 * @brief 先验证清单原文签名，再按固定字段顺序解析版本化协议。
 */
#include "ManifestTrust.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <ctime>
#include <monocypher-ed25519.h>
#include <regex>
#include <set>
#include <string_view>

namespace EasyKiConverter::UpdateTrust {
namespace {
struct Pin {
    std::string_view channel;  ///< 允许使用该密钥的唯一通道。
    std::string_view id;  ///< 公钥指纹。
    std::string_view hex;  ///< 公钥原始字节的小写十六进制。
};

#include "UpdateTrustPins.inc"

constexpr std::string_view Hex = "0123456789abcdef";  ///< 协议固定小写。
constexpr std::string_view Alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";  ///< 标准编码。

/**
 * @brief 只接受规范化的 64 字节签名，拒绝空白、尾随内容和非零填充位。
 */
bool decode(std::string_view encoded, std::array<uint8_t, 64>& output) {
    if (encoded.size() != 88 || encoded.substr(86) != "==")
        return false;
    unsigned bits = 0;  ///< 当前可输出的位数。
    unsigned pending = 0;  ///< 未写入的低位。
    size_t index = 0;  ///< 输出偏移量。
    for (const char c : encoded.substr(0, 86)) {
        const auto n = Alphabet.find(c);  ///< 单个编码字符。
        if (n == std::string_view::npos)
            return false;
        pending = (pending << 6) | static_cast<unsigned>(n);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            output[index++] = static_cast<uint8_t>(pending >> bits);
        }
    }
    return index == output.size() && (pending & 15U) == 0;
}

/**
 * @brief 可信公钥只从构建产物读取；签名不绑定其他通道。
 */
std::string_view authenticate(const std::string& raw, const std::string& signature, const std::string& channel) {
    std::array<uint8_t, 64> sig{};  ///< 解码后的签名。
    if (raw.empty() || raw.size() > 65536 || !decode(signature, sig))
        return {};
    for (const auto& pin : keys) {
        if (pin.channel != channel || pin.hex.size() != 64)
            continue;
        std::array<uint8_t, 32> key{};  ///< 构建时已检查字符范围和长度。
        for (size_t i = 0; i < key.size(); ++i)
            key[i] = static_cast<uint8_t>(Hex.find(pin.hex[2 * i]) * 16 + Hex.find(pin.hex[2 * i + 1]));
        if (crypto_ed25519_check(sig.data(), key.data(), reinterpret_cast<const uint8_t*>(raw.data()), raw.size()) == 0)
            return pin.id;
    }
    return {};
}

/**
 * @brief 协议只接受紧凑、键排序的 ASCII 子集，不允许重复字段、命令、路径或转义。
 */
struct Reader {
    std::string_view rest;  ///< 尚未解析的已验签原文。

    /**
     * @brief 消费固定字段前缀，失败时保留当前位置。
     */
    bool take(std::string_view expected) {
        if (rest.substr(0, expected.size()) != expected)
            return false;
        rest.remove_prefix(expected.size());
        return true;
    }

    /**
     * @brief 只接受有界且无需转义的字符串。
     */
    bool field(std::string_view prefix, std::string& value) {
        if (!take(prefix) || !take("\""))
            return false;
        const auto end = rest.find('"');  ///< 限制单个标识符长度，禁止嵌套数据。
        if (!end || end > 256 ||
            rest.substr(0, end).find_first_not_of(
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+._-") != std::string_view::npos)
            return false;
        value.assign(rest.substr(0, end));
        rest.remove_prefix(end + 1);
        return true;
    }

    /**
     * @brief 只接受可精确表示的正整数。
     */
    bool number(std::string_view prefix, std::uint64_t& value) {
        if (!take(prefix) || rest.empty() || rest.front() == '0')
            return false;
        const auto result = std::from_chars(rest.data(), rest.data() + rest.size(), value);  ///< 只接收正整数。
        if (result.ec != std::errc() || value > 9007199254740991ULL)
            return false;
        rest.remove_prefix(result.ptr - rest.data());
        return true;
    }
};

/**
 * @brief 按平台及通道约束数量，拒绝混入其他版本或不完整的发布。
 */
bool validVersion(const std::string& channel, const std::string& version, const std::string& commit) {
    if (version.size() > 96 || commit.size() != 40 || commit.find_first_not_of(Hex) != std::string::npos)
        return false;
    /**
     * @brief 限制正式版本各段长度并拒绝前导零。
     */
    static const std::regex stable(R"((0|[1-9]\d{0,4})\.(0|[1-9]\d{0,4})(\.(0|[1-9]\d{0,4}))?)");  ///< 正式版本。
    static const std::regex beta(
        R"(\d{1,5}\.\d{1,5}(-rc[1-9]\d{0,8}|\.\d{1,5}-(beta|rc)\.[1-9]\d{0,8}))");  ///< 候选版本。
    // 夜间构建必须携带完整日期、流水号及同一提交的缩写。
    static const std::regex nightly(R"(\d{1,5}\.\d{1,5}(\.\d{1,5})?-dev\.\d{8}\.[1-9]\d{0,14}\+git\.[a-f0-9]{12})");
    return (channel == "stable" && std::regex_match(version, stable)) ||
           (channel == "beta" && std::regex_match(version, beta)) ||
           (channel == "nightly" && std::regex_match(version, nightly) &&
            version.substr(version.size() - 12) == commit.substr(0, 12));
}
}  // namespace

/**
 * @brief 检查通道是否仍有可用的公钥。
 */
bool configured(const std::string& channel) {
    return !channel.empty() &&
           std::any_of(std::begin(keys), std::end(keys), [&](const Pin& key) { return key.channel == channel; });
}

/**
 * @brief 撤销或验证失败不能成为启用普通下载的理由。
 */
bool allowsManualDownload(const std::string& channel) {
    return !channel.empty() &&
           std::find(std::begin(manualChannels), std::end(manualChannels), channel) != std::end(manualChannels);
}

/**
 * @brief 检测是否已配置发布证书。
 */
bool publisherConfigured() {
    return publishers[0][0] != 0;
}

/**
 * @brief 按小写十六进制证书指纹匹配发布者。
 */
bool trustedPublisher(const std::string& lowercaseHex) {
    return lowercaseHex.size() == 64 &&
           std::find(std::begin(publishers), std::end(publishers), lowercaseHex) != std::end(publishers);
}

/**
 * @brief 按通道生成唯一制品名，拒绝非官方平台组合。
 */
std::string packageName(const std::string& channel,
                        const std::string& version,
                        const std::string& platform,
                        const std::string& architecture,
                        const std::string& distribution) {
    if ((architecture != "x86_64" && architecture != "arm64") ||
        (channel != "stable" && channel != "nightly" && channel != "beta"))
        return {};
    const bool stable = channel == "stable";  ///< 仅正式发布提供系统安装程序。
    const auto prefix = "EasyKiConverter-" + version + "-" + platform + "-";  ///< 版本与文件名严格绑定。
    if (platform == "windows") {
        if (distribution == "portable")
            return prefix + architecture + "-portable.zip";
        if (stable && distribution == "installer")
            return prefix + architecture + "-installer.exe";
        if (stable && distribution == "msix")
            return prefix + architecture + ".msix";
    }
    if (platform == "macos" && distribution == "dmg" && channel != "beta")
        return prefix + architecture + ".dmg";
    if (platform == "linux") {
        const auto common = prefix + (architecture == "arm64" ? "aarch64" : "x86_64");  ///< 通用 Linux 架构名称。
        if (distribution == "appimage")
            return common + ".AppImage";
        if (stable && distribution == "deb")
            return prefix + (architecture == "arm64" ? "arm64" : "amd64") + ".deb";
        if (stable && distribution == "rpm")
            return common + ".rpm";
        if (stable && distribution == "arch")
            return common + ".pkg.tar.zst";
    }
    return {};
}

/**
 * @brief 验签后严格核对完整制品、时效和发布身份。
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
            std::uint64_t minimumSequence) {
    const auto key = authenticate(manifest, signature, channel);  ///< 认证先于解析。
    if (key.empty() || filename.empty() ||
        packageName(channel, target, platform, architecture, distribution) != filename)
        return false;
    Reader input{manifest};  ///< 严格消费所有字段。
    if (!input.take("{\"applicationId\":\"EasyKiConverter\",\"assets\":["))
        return false;
    std::set<std::string> names;  ///< 全量验证唯一制品集。
    const size_t required = channel == "stable" ? 16 : channel == "beta" ? 4 : 6;  ///< 各通道要求的完整矩阵。
    bool found = false;  ///< 下载目标也必须命中同一签名记录。
    do {
        std::string arch, kind, name, os, hash;  ///< 当前制品字段。
        uint64_t bytes = 0;  ///< 制品大小上限为一 GiB。
        if (!input.field("{\"architecture\":", arch) || !input.field(",\"distribution\":", kind) ||
            !input.field(",\"name\":", name) || !input.field(",\"platform\":", os) ||
            !input.field(",\"sha256\":", hash) || !input.number(",\"size\":", bytes) || !input.take("}") ||
            bytes > 1073741824ULL || hash.size() != 64 || hash.find_first_not_of(Hex) != std::string::npos ||
            name != packageName(channel, target, os, arch, kind) || (!names.empty() && name <= *names.rbegin()) ||
            !names.insert(name).second || names.size() > required)
            return false;
        if (name == filename && size == bytes && hash == digest)
            found = true;
    } while (input.take(","));
    std::string declared, commit, id, tag, version;  ///< 发布身份及签名者标识。
    uint64_t issued = 0, expires = 0, sequence = 0;  ///< 单调发布序列及有效窗口。
    if (!found || names.size() != required || !input.field("],\"channel\":", declared) || declared != channel ||
        !input.field(",\"commit\":", commit) || !input.number(",\"expiresAt\":", expires) ||
        !input.number(",\"issuedAt\":", issued) || !input.field(",\"keyId\":", id) || id != key ||
        !input.number(",\"schemaVersion\":1,\"sequence\":", sequence) || sequence < minimumSequence ||
        !input.field(",\"tag\":", tag) || !input.field(",\"version\":", version) || version != target ||
        !input.take("}") || !input.rest.empty() || !validVersion(channel, target, commit))
        return false;
    if (channel == "nightly") {
        const auto plus = version.find('+');  ///< 提交标识前的序列边界。
        const auto start = version.rfind('.', plus) + 1;  ///< 每日构建序号。
        std::uint64_t serial = 0;  ///< 末两位必须对应同一次重试。
        if (std::from_chars(version.data() + start, version.data() + plus, serial).ec != std::errc() || serial < 101 ||
            serial % 100 == 0 || serial % 100 != sequence % 100)
            return false;
    }
    const auto now = std::time(nullptr);  ///< 依据本机 UTC 时间拒绝过期或未来的发布。
    const auto limit = 86400ULL * (channel == "stable" ? 90 : channel == "beta" ? 30 : 7);  ///< 最大有效期。
    return now > 0 && issued <= static_cast<uint64_t>(now) && expires > static_cast<uint64_t>(now) &&
           expires - issued == limit &&
           (channel == "nightly" ? tag == "nightly" : tag == "v" + version || tag == "V" + version);
}
}  // namespace EasyKiConverter::UpdateTrust
