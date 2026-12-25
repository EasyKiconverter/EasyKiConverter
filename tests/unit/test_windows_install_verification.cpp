/**
 * @file test_windows_install_verification.cpp
 * @brief 用临时文件测试包摘要、版本资源、目录摘要和安装失败恢复决策，禁止实际启动安装程序。
 */
#include "../../src/update/WindowsInstallVerification.h"

/**
 * @brief 向目标路径覆盖写入固定文本，写入不完整即失败。
 * @param path 目标文件完整路径。
 * @param content 待写入的文本内容。
 * @return 完整写入返回 true。
 */
bool writeFile(const wchar_t* path, const char* content) {
    HANDLE file = CreateFileW(  ///< 覆盖创建目标文件。
        path,
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;  ///< 本轮实际写入长度。
    const DWORD size = static_cast<DWORD>(std::char_traits<char>::length(content));  ///< 待写入字节数。
    const bool ok = WriteFile(file, content, size, &written, nullptr) && written == size;  ///< 必须完整落盘。
    CloseHandle(file);
    return ok;
}

/**
 * @brief 在临时目录验证目录摘要的确定性与对增删改文件的区分能力。
 */
bool directorySummaryTests() {
    using namespace EasyKiConverter::Install;
    wchar_t temp[MAX_PATH]{};  ///< 系统临时目录。
    wchar_t root[MAX_PATH]{};  ///< 本测试独占的临时目录。
    if (!GetTempPathW(MAX_PATH, temp) || !GetTempFileNameW(temp, L"ekc", 0, root))
        return false;
    DeleteFileW(root);  ///< 占位文件让位给同名目录。
    if (!CreateDirectoryW(root, nullptr))
        return false;
    const std::wstring base = root;  ///< 临时目录根路径。
    const std::wstring first = base + L"\\a.txt";  ///< 根目录测试文件。
    const std::wstring sub = base + L"\\sub";  ///< 子目录，覆盖递归遍历。
    bool ok = CreateDirectoryW(sub.c_str(), nullptr) != FALSE;  ///< 累积全部断言结果。
    const std::wstring second = sub + L"\\b.txt";  ///< 子目录测试文件。
    ok = ok && writeFile(first.c_str(), "alpha") && writeFile(second.c_str(), "beta");
    std::string initial;  ///< 初始目录摘要。
    std::string repeat;  ///< 同一目录重复计算的摘要。
    ok = ok && directorySummary(base, initial) && directorySummary(base, repeat) && initial == repeat;
    ok = ok && writeFile(first.c_str(), "alpha2");  ///< 同名文件内容变化。
    std::string changed;  ///< 内容被修改后的摘要。
    ok = ok && directorySummary(base, changed) && changed != initial;
    const std::wstring third = base + L"\\c.txt";  ///< 根目录新增文件路径。
    ok = ok && writeFile(third.c_str(), "gamma");
    std::string added;  ///< 新增文件后的摘要。
    ok = ok && directorySummary(base, added) && added != changed;
    ok = ok && DeleteFileW(second.c_str());
    std::string removed;  ///< 删除文件后的摘要。
    ok = ok && directorySummary(base, removed) && removed != added;
    std::string missing;  ///< 不存在目录的摘要输出必须保持为空。
    ok = ok && !directorySummary(base + L"\\none", missing) && missing.empty();
    DeleteFileW(first.c_str());  ///< 清理测试文件。
    DeleteFileW(third.c_str());
    RemoveDirectoryW(sub.c_str());
    RemoveDirectoryW(root.c_str());
    return ok;
}

/**
 * @brief 用可注入的退出码与目录摘要桩验证恢复路径选择，全程不启动安装器。
 */
bool dispatchTests() {
    using namespace EasyKiConverter::Install;
    int recovered = 0;  ///< 自动恢复桩被调用次数。
    int manual = 0;  ///< 人工恢复桩被调用次数。
    const auto succeed = [&recovered] {  ///< 恢复成功的自动恢复桩。
        ++recovered;
        return true;
    };
    const auto fail = [&recovered] {  ///< 恢复失败的自动恢复桩。
        ++recovered;
        return false;
    };
    const auto manualPath = [&manual] { ++manual; };  ///< 记录 recoveryRequired 的人工恢复桩。
    bool ok = true;  ///< 累积全部断言结果。
    // 零退出码表示安装器成功，不触发任何恢复路径。
    dispatchInstallerExit(0, "same", "same", succeed, manualPath);
    ok = ok && recovered == 0 && manual == 0;
    // 非零退出且目录未改动：自动恢复路径被调用，不记录人工恢复。
    dispatchInstallerExit(1, "same", "same", succeed, manualPath);
    ok = ok && recovered == 1 && manual == 0;
    // 非零退出且目录已改动：仍走 recoveryRequired，不自动恢复。
    dispatchInstallerExit(1, "before", "after", succeed, manualPath);
    ok = ok && recovered == 1 && manual == 1;
    // 非零退出、未改动但自动恢复失败：回落人工恢复，安全失败。
    dispatchInstallerExit(1, "same", "same", fail, manualPath);
    ok = ok && recovered == 2 && manual == 2;
    // 未取得安装前基线：无法证明未改动，保持人工恢复。
    dispatchInstallerExit(1, "", "same", succeed, manualPath);
    return ok && recovered == 2 && manual == 3;
}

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
    ok = ok && directorySummaryTests() && dispatchTests();
    return ok ? 0 : 1;
}
