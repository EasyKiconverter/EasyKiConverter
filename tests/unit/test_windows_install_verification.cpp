/**
 * @file test_windows_install_verification.cpp
 * @brief 用临时文件测试摘要和系统版本资源，禁止实际启动安装程序。
 */
#include "../../src/update/WindowsInstallVerification.h"

/**
 * @brief 验证已知摘要、相同长度的内容变化和缺失版本资源。
 */
int main() {
    using namespace EasyKiConverter::Install;
    wchar_t temp[MAX_PATH]{};  ///< 系统临时目录。
    wchar_t path[MAX_PATH]{};  ///< 每次测试独立的临时文件。
    if (!GetTempPathW(MAX_PATH, temp) || !GetTempFileNameW(temp, L"ekc", 0, path))
        return 1;
    // 标准测试向量 abc 的摘要。
    const std::wstring expected = L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    bool ok = true;  ///< 不依赖仅在调试模式生效的断言。
    for (const auto data : {"abc", "abd"}) {
        // 测试文件在句柄关闭后由测试清理。
        HANDLE file = CreateFileW(path, GENERIC_WRITE | GENERIC_READ, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            ok = false;
            break;
        }
        DWORD written = 0;  ///< 实际写入长度。
        ok = ok && WriteFile(file, data, 3, &written, nullptr) && written == 3 &&
             SetFilePointer(file, 0, nullptr, FILE_BEGIN) == 0 && verifyPackage(file, expected) == (data[2] == 'c');
        CloseHandle(file);
    }
    ok = ok && !matchesVersion(path, L"1.2.3");
    DeleteFileW(path);
    wchar_t executable[MAX_PATH]{};  ///< 使用与主程序相同的版本资源。
    ok = ok && GetModuleFileNameW(nullptr, executable, MAX_PATH) && matchesVersion(executable, EXPECTED_VERSION) &&
         !matchesVersion(executable, L"invalid");
    return ok ? 0 : 1;
}
