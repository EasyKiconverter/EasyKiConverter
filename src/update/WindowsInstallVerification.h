/**
 * @file WindowsInstallVerification.h
 * @brief 安装前后独立于 Qt 的校验函数。
 */
#pragma once
// BCrypt 接口依赖 Windows 基础类型，必须先包含系统头文件。
// clang-format off
#include <windows.h>
#include <bcrypt.h>
// clang-format on
#include <string>
#include <vector>

namespace EasyKiConverter::Install {
/**
 * @brief 分块复核安装包，调用方在安装期间保持文件只读。
 * @param file 安装包句柄。
 * @param expected 发布记录中的小写十六进制摘要。
 */
inline bool verifyPackage(HANDLE file, const std::wstring& expected) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;  ///< 系统摘要算法。
    BCRYPT_HASH_HANDLE hash = nullptr;  ///< 当前文件的摘要上下文。
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    bool ok = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;  ///< 读取失败不得当作文件结尾。
    unsigned char buffer[65536];  ///< 流式读取缓冲区。
    DWORD count = 0;  ///< 本轮字节数。
    do {
        ok = ok && ReadFile(file, buffer, sizeof(buffer), &count, nullptr) &&
             (!count || BCryptHashData(hash, buffer, count, 0) >= 0);
    } while (ok && count);
    unsigned char digest[32]{};  ///< 二进制摘要。
    ok = ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0;
    if (hash)
        BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    std::wstring actual;  ///< 与主程序传递的摘要格式保持一致。
    constexpr wchar_t digits[] = L"0123456789abcdef";  ///< 十六进制字符表。
    for (auto byte : digest) {
        actual += digits[byte >> 4];
        actual += digits[byte & 15];
    }
    return ok && actual == expected;
}

/**
 * @brief 从固定版本资源核对安装结果。
 * @param path 主程序路径。
 * @param target 目标版本。
 */
inline bool matchesVersion(const std::wstring& path, const std::wstring& target) {
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);  ///< 版本资源长度。
    std::vector<BYTE> data(size);  ///< 版本资源内容。
    VS_FIXEDFILEINFO* info = nullptr;  ///< 固定版本信息。
    UINT length = 0;  ///< 结构长度。
    if (!size || !GetFileVersionInfoW(path.c_str(), 0, size, data.data()) ||
        !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) ||
        length < sizeof(VS_FIXEDFILEINFO) || info->dwSignature != VS_FFI_SIGNATURE)
        return false;
    wchar_t* display = nullptr;  ///< 正式版、候选版和夜间构建都使用完整展示版本。
    if (VerQueryValueW(
            data.data(), L"\\StringFileInfo\\040904b0\\ProductVersion", reinterpret_cast<void**>(&display), &length) &&
        display && length > 1)
        return std::wstring(display, length - 1) == target;
    return std::to_wstring(HIWORD(info->dwFileVersionMS)) + L"." + std::to_wstring(LOWORD(info->dwFileVersionMS)) +
               L"." + std::to_wstring(HIWORD(info->dwFileVersionLS)) ==
           target;
}

}  // namespace EasyKiConverter::Install
