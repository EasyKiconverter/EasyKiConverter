/**
 * @file WindowsInstallWorker.cpp
 * @brief 等待主程序退出，复核安装包并以原用户身份重启指定版本。
 */
#include "WindowsInstallVerification.h"

#include <shellapi.h>

namespace {
/**
 * @brief 等待退出并通过系统授权安装，禁止强制关闭其他应用。
 * @param args 父进程、应用路径、安装包路径、摘要和版本。
 */
bool install(wchar_t** args) {
    const auto pid = static_cast<DWORD>(wcstoul(args[1], nullptr, 10));  ///< 发起安装的主进程。
    HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, pid);  ///< 可能已经退出。
    if (!parent && GetLastError() != ERROR_INVALID_PARAMETER)
        return false;
    if (parent) {
        const DWORD result = WaitForSingleObject(parent, 120000);  ///< 超时后放弃安装。
        CloseHandle(parent);
        if (result != WAIT_OBJECT_0)
            return false;
    }
    const std::wstring app(args[2]);  ///< 原程序路径。
    const auto directory = app.substr(0, app.find_last_of(L"\\/"));  ///< 当前安装目录。
    // 显示安装进度，保留系统授权，禁止系统重启。
    const std::wstring options = L"/SILENT /NORESTART /NOCLOSEAPPLICATIONS /DIR=\"" + directory + L"\"";
    // 保持只读共享直到安装程序结束。
    HANDLE file = CreateFileW(
        args[3], GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    SHELLEXECUTEINFOW setup{sizeof(setup)};  ///< 仅安装程序请求管理员权限。
    setup.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    setup.lpVerb = L"runas";
    setup.lpFile = args[3];
    setup.lpParameters = options.c_str();
    setup.lpDirectory = directory.c_str();
    setup.nShow = SW_SHOWNORMAL;
    // 用户取消授权也视为未完成。
    const bool started =
        EasyKiConverter::Install::verifyPackage(file, args[4]) && ShellExecuteExW(&setup) && setup.hProcess;
    DWORD code = 1;  ///< 仅退出码为零表示成功。
    const bool success = started && WaitForSingleObject(setup.hProcess, INFINITE) == WAIT_OBJECT_0 &&
                         GetExitCodeProcess(setup.hProcess, &code) && code == 0;
    if (setup.hProcess)
        CloseHandle(setup.hProcess);
    CloseHandle(file);
    if (!success || !EasyKiConverter::Install::matchesVersion(app, args[5]))
        return false;
    STARTUPINFOW startup{sizeof(startup)};  ///< 使用助手的用户令牌。
    PROCESS_INFORMATION child{};  ///< 新版本进程。
    if (!CreateProcessW(app.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, directory.c_str(), &startup, &child))
        return false;
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return true;
}
}  // namespace

/** @brief 安装助手入口，失败后保留安装包供手动处理。 */
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int count = 0;  ///< 系统解析的参数个数。
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);  ///< 不经命令解释器。
    const bool ok = args && count == 6 && install(args);  ///< 拒绝不完整请求。
    LocalFree(args);
    if (!ok)
        MessageBoxW(nullptr,
                    L"安装或重启未完成，请检查安装目录和下载的安装包。\nInstallation or restart did not complete. "
                    L"Check the installed version and downloaded package.",
                    L"EasyKiConverter",
                    MB_ICONWARNING);
    return ok ? 0 : 1;
}
