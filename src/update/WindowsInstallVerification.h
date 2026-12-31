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
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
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

/**
 * @brief 计算安装目录全部普通文件的确定性摘要，安装前后比对可证明目录是否被改动。
 * @param root 安装目录绝对路径。
 * @param summary 输出的小写十六进制摘要；失败时置空。
 * @return 成功遍历并计算返回 true，目录缺失、含链接或文件不可读时返回 false。
 */
inline bool directorySummary(const std::wstring& root, std::string& summary) {
    summary.clear();
    std::wstring base = root;  ///< 去除结尾分隔符后的根目录，用于拼接相对路径。
    while (base.size() > 3 && (base.back() == L'\\' || base.back() == L'/'))
        base.pop_back();
    BCRYPT_ALG_HANDLE algorithm = nullptr;  ///< 系统摘要算法。
    BCRYPT_HASH_HANDLE hash = nullptr;  ///< 整个目录内容的摘要上下文。
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) < 0) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
        return false;
    }
    std::vector<std::pair<std::wstring, std::wstring>> files;  ///< 相对路径到完整路径的待摘要文件。
    std::vector<std::wstring> pending{base};  ///< 尚未枚举的目录栈。
    bool ok = true;  ///< 任何拒绝或读取失败都终止计算并丢弃摘要。
    while (ok && !pending.empty()) {
        const std::wstring current = pending.back();  ///< 当前枚举目录。
        pending.pop_back();
        WIN32_FIND_DATAW item{};  ///< 目录项属性。
        HANDLE scan = FindFirstFileW((current + L"\\*").c_str(), &item);  ///< 当前目录枚举句柄。
        if (scan == INVALID_HANDLE_VALUE) {
            ok = false;
            break;
        }
        do {
            const std::wstring name = item.cFileName;  ///< 目录项名称。
            if (name == L"." || name == L"..")
                continue;
            const std::wstring child = current + L"\\" + name;  ///< 目录项完整路径。
            // 拒绝重解析点和设备对象，摘要只覆盖安装目录内的普通文件。
            if (item.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) {
                ok = false;
                break;
            }
            if (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                pending.push_back(child);
            else
                files.emplace_back(child.substr(base.size() + 1), child);  ///< 相对路径使摘要不依赖盘符和根目录位置。
        } while (FindNextFileW(scan, &item));
        ok = ok && GetLastError() == ERROR_NO_MORE_FILES;  ///< 只接受正常枚举完毕。
        FindClose(scan);
    }
    std::sort(files.begin(), files.end());  ///< 按相对路径排序，保证摘要确定性。
    unsigned char buffer[65536];  ///< 流式读取缓冲区。
    for (const auto& entry : files) {
        if (!ok)
            break;
        const wchar_t stop = L'\0';  ///< 路径终止符，文件名本身不含空字符。
        // BCrypt 接口未把输入声明为 const，按 API 约定去除 const 后传入只读缓冲。
        ok = ok &&
             BCryptHashData(hash,
                            const_cast<unsigned char*>(reinterpret_cast<const unsigned char*>(entry.first.data())),
                            static_cast<ULONG>(entry.first.size() * sizeof(wchar_t)),
                            0) >= 0 &&
             BCryptHashData(
                 hash, const_cast<unsigned char*>(reinterpret_cast<const unsigned char*>(&stop)), sizeof(stop), 0) >= 0;
        HANDLE file = CreateFileW(  ///< 只读打开待摘要文件。
            entry.second.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT,
            nullptr);
        LARGE_INTEGER length{};  ///< 文件长度，混入摘要防止内容边界混淆。
        std::uint64_t consumed = 0;  ///< 已读取字节数，用于核对文件长度。
        DWORD count = 0;  ///< 本轮读取字节数。
        ok = ok && file != INVALID_HANDLE_VALUE && GetFileSizeEx(file, &length) &&
             BCryptHashData(hash, reinterpret_cast<unsigned char*>(&length.QuadPart), sizeof(length.QuadPart), 0) >= 0;
        while (ok) {
            count = 0;  ///< 每轮清零，读取失败不得累加未定义值。
            if (!ReadFile(file, buffer, sizeof(buffer), &count, nullptr) || !count)
                break;
            if (BCryptHashData(hash, buffer, count, 0) < 0) {
                ok = false;
                break;
            }
            consumed += count;
        }
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
        ok = ok && consumed == static_cast<std::uint64_t>(length.QuadPart);  ///< 长度不符说明读取期间文件被改动。
    }
    unsigned char digest[32]{};  ///< 二进制摘要。
    ok = ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0;
    if (hash)
        BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!ok)
        return false;
    constexpr wchar_t digits[] = L"0123456789abcdef";  ///< 十六进制字符表。
    for (auto byte : digest) {
        summary += static_cast<char>(digits[byte >> 4]);
        summary += static_cast<char>(digits[byte & 15]);
    }
    return true;
}

/**
 * @brief 安装器退出后按注入状态选择恢复路径，回调由安装助手提供、测试可替换为桩。
 * @param exitCode 注入的安装器进程退出码，零表示安装器报告成功，不触发恢复路径。
 * @param before 注入的安装前目录摘要，空串表示未取得基线。
 * @param after 注入的安装后目录摘要，空串表示未取得结果。
 * @param autoRecover 自动恢复并重启原版的回调，返回恢复是否成功。
 * @param manualRecovery 记录 recoveryRequired 的人工恢复回调。
 */
template <typename AutoRecover, typename ManualRecovery>
inline void dispatchInstallerExit(int exitCode,
                                  const std::string& before,
                                  const std::string& after,
                                  AutoRecover&& autoRecover,
                                  ManualRecovery&& manualRecovery) {
    if (exitCode == 0)
        return;
    if (!before.empty() && before == after && autoRecover())
        return;
    manualRecovery();
}

}  // namespace EasyKiConverter::Install
