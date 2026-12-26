/**
 * @file WindowsInstallWorker.cpp
 * @brief 仅接受已验证的本机交接；退出前完成准备，安装后检查版本和健康状态。
 */
#include "WindowsNative.h"
#include "WindowsPortable.h"

#include <algorithm>
#include <cwchar>
#include <memory>
#include <shellapi.h>
#include <tlhelp32.h>

namespace EasyKiConverter::Install::Native {
namespace {
/**
 * @brief 安装操作是否已真正进入可能改写文件的阶段。
 */
enum class Outcome { NotStarted, Cancelled, Modified, Succeeded };

/**
 * @brief 拒绝映射中未终止或为空的请求字段。
 */
template <typename T, std::size_t N>
bool unpackField(const T (&array)[N], std::basic_string<T>& target) {
    const auto end = std::find(array, array + N, T{});  ///< 仅从有界、正确终止的字段解析。
    if (end == array || end == array + N)
        return false;
    target.assign(array, end);
    return true;
}

/**
 * @brief 反序列化固定版本的交接协议，拒绝无效状态和标记。
 */
bool decode(const Envelope& data, Request& request) {
    request.size = data.size;
    request.minimumSequence = data.minimumSequence;
    request.explicitChoice = data.explicitChoice == 1;
    return data.schema == protocol && data.explicitChoice <= 1 && data.status == Status::Pending &&
           unpackField(data.transactionId, request.transactionId) && unpackField(data.package, request.package) &&
           unpackField(data.current, request.current) && unpackField(data.target, request.target) &&
           unpackField(data.channel, request.channel) && unpackField(data.distribution, request.distribution) &&
           unpackField(data.architecture, request.architecture) && unpackField(data.digest, request.digest) &&
           unpackField(data.manifest, request.manifest) && unpackField(data.signature, request.signature);
}

/**
 * @brief 要求安装助手由映射中指定的真实主进程直接启动。
 */
bool directChild(DWORD pid) {
    if (!pid)
        return false;
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));  ///< 不接受其他无关进程的句柄。
    PROCESSENTRY32W current{};  ///< 当前进程与启动者的关系。
    current.dwSize = sizeof(current);
    if (snapshot && Process32FirstW(snapshot.get(), &current)) {
        do {
            if (current.th32ProcessID == GetCurrentProcessId())
                return current.th32ParentProcessID == pid;
        } while (Process32NextW(snapshot.get(), &current));
    }
    return false;
}

/**
 * @brief 核对目录、版本身份和可执行文件的发布者。
 */
bool validInstallation(const fs::path& directory, const Request& request, bool original) {
    const auto program = directory / "easykiconverter.exe";  ///< 同目录固定入口。
    const auto& version = original ? request.current : request.target;  ///< 对应交接前后版本。
    if (!plain(directory, true) || !safeParents(directory) || !matchesVersion(program.native(), wide(version)))
        return false;
    for (const auto name : {"easykiconverter.exe", "easyki-update-worker.exe", "easyki-log-worker.exe"}) {
        if (!verifyPublisher((directory / name).native()))
            return false;
    }
    std::string marker;  ///< 严格比对打包工具生成的固定格式，拒绝不明分发身份。
    if (!readSmall(directory / "distribution.json", marker, 4096))
        return false;
    marker.erase(
        std::remove_if(
            marker.begin(), marker.end(), [](char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r'; }),
        marker.end());
    for (const auto channel : {"stable", "beta", "nightly"}) {
        if ((!original || !request.explicitChoice) && request.channel != channel)
            continue;
        const std::string expected =
            "{\"schemaVersion\":1,\"applicationId\":\"EasyKiConverter\",\"platform\":\"windows\",\"architecture\":\"" +
            request.architecture + "\",\"distribution\":\"" + request.distribution + "\",\"channel\":\"" + channel +
            "\",\"version\":\"" + version + "\"}";  ///< 与分发标记匹配，清单另行验签。
        if (marker == expected)
            return true;
    }
    return false;
}

/**
 * @brief 授权 Inno Setup 原位覆盖，区分取消、未启动和安装器退出码。
 * @param where 已核实的安装位置。
 * @param request 已验证的交接请求。
 * @param exitCode 输出安装器进程退出码，无法取得时保持非零值。
 * @return 安装操作是否已真正进入可能改写文件的阶段。
 */
Outcome installInPlace(const Location& where,  ///< 已核实的安装位置。
                       const Request& request,  ///< 已验证的交接请求。
                       int& exitCode) {  ///< 输出安装器进程退出码。
    exitCode = 1;  ///< 未取得安装器退出码前一律按失败处理，禁止把未知当作成功。
    const auto token = randomId();  ///< 一次性安装交接标记，避免固定开关跳过目录闸门。
    if (token.empty())
        return Outcome::NotStarted;
    auto permission = exclusive(mutexName(where, L"Handoff." + token));  ///< 安装器必须核对同目录事务和当前交接。
    if (!permission)
        return Outcome::NotStarted;
    // 命令行只取已验证进程的安装目录，更新元数据没有扩展指令入口。
    const auto options = L"/SILENT /NORESTART /NOCLOSEAPPLICATIONS /NORESTARTAPPLICATIONS /EASYKIUPDATE=" + token +
                         L" /DIR=\"" + where.directory.native() + L"\"";
    SHELLEXECUTEINFOW setup{};  ///< 仅安装器请求系统授权，重启由普通用户助手负责。
    setup.cbSize = sizeof(setup);
    setup.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    setup.lpVerb = L"runas";
    setup.lpFile = request.package.c_str();
    setup.lpParameters = options.c_str();
    setup.lpDirectory = where.directory.c_str();
    setup.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&setup))
        return GetLastError() == ERROR_CANCELLED ? Outcome::Cancelled : Outcome::NotStarted;
    Handle process(setup.hProcess);  ///< 无法获取安装器执行结果时禁止启动不明状态的程序。
    DWORD code = 1;  ///< 仅零值表示无需系统重启的成功。
    if (!process || WaitForSingleObject(process.get(), INFINITE) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(process.get(), &code) || code != 0) {
        exitCode = static_cast<int>(code);  ///< 保留真实非零退出码；未知时保持失败缺省值。
        return Outcome::Modified;
    }
    exitCode = 0;  ///< 安装器报告成功。
    return Outcome::Succeeded;
}

/**
 * @brief 等待日志工作进程收尾，再次确认安装目录没有其他实例。
 */
bool directoryIdle(const Location& where) {
    const auto until = GetTickCount64() + 5000;  ///< 为正常退出的内部日志写入器留出收尾时间。
    while (occupied(mutexName(where, L"Running")) && GetTickCount64() < until)
        Sleep(50);
    return !occupied(mutexName(where, L"Running")) && !occupied(mutexName(where, L"Installing")) &&
           !otherInstances(where, 0);
}

/**
 * @brief 只在安装未修改文件或备份已经完全恢复时重启原版。
 */
bool recoverOriginal(const Location& where,
                     const Request& request,
                     Handle& gate,
                     const std::string& state,
                     const std::string& reason) {
    if (!gate || !directoryIdle(where) || !validInstallation(where.directory, request, true) ||
        !saveStage(where, request, state, reason))
        return false;
    gate.reset();
    bool exited = false;  ///< 不强制终止未按时就绪的原应用。
    return startAndWait(where, exited);
}

/**
 * @brief 统筹安装、重启、健康检查及可安全执行的便携版回滚。
 * @param where 已核实的安装位置。
 * @param request 已验证的交接请求。
 * @param gate 阻止同目录新增实例的运行标记。
 * @param portable 便携版改名安装状态，安装器分发传空。
 * @return 升级完成并健康确认返回 true。
 */
bool execute(const Location& where, const Request& request, Handle& gate, Portable* portable) {
    if (!directoryIdle(where)) {
        saveStage(where, request, "failed", "busy");
        return false;
    }
    if (!validateRequest(request) || !saveStage(where, request, "installing")) {
        // 准备完成后受管文件仍可能变化，前置检查失败也必须验证完整原版。
        if ((portable && !portable->originalPresent()) || !recoverOriginal(where, request, gate, "failed", "preflight"))
            saveStage(where, request, "recoveryRequired", "preflight location=install-directory");
        return false;
    }
    std::string before;  ///< 安装前的安装目录摘要基线，仅安装器路径需要。
    if (!portable && !directorySummary(where.directory.native(), before)) {
        saveStage(where, request, "recoveryRequired", "summary");
        return false;
    }
    int exitCode = 1;  ///< 安装器进程退出码，成功安装后由 installInPlace 置零。
    // 安装器和便携版共享后续验证流程：便携版走改名切换，安装器走原位覆盖。
    const auto result = portable ? (portable->activate()          ? Outcome::Succeeded
                                    : portable->originalPresent() ? Outcome::NotStarted
                                                                  : Outcome::Modified)
                                 : installInPlace(where, request, exitCode);
    if (result == Outcome::Cancelled || result == Outcome::NotStarted) {
        if (!recoverOriginal(where,
                             request,
                             gate,
                             result == Outcome::Cancelled ? "cancelled" : "failed",
                             result == Outcome::Cancelled ? "uac" : "launch"))
            saveStage(where, request, "recoveryRequired", "original");
        return false;
    }
    if (!portable) {
        std::string after;  ///< 安装器退出后的安装目录摘要，与基线比对判断是否改动。
        if (result == Outcome::Modified && !directorySummary(where.directory.native(), after))
            after.clear();  ///< 摘要失败按无法证明未改动处理。
        // 安装器早退未改动目录时自动恢复并重启原版；已改动或无法证明完整时保持人工恢复。
        dispatchInstallerExit(
            exitCode,
            before,
            after,
            [&] { return recoverOriginal(where, request, gate, "failed", "early"); },
            [&] { saveStage(where, request, "recoveryRequired", "install"); });
        if (result != Outcome::Succeeded)
            return false;
    }
    bool exited = true;  ///< 仍在运行的目标版本不能被替换或强制终止。
    bool valid =
        result == Outcome::Succeeded && validInstallation(where.directory, request, false);  ///< 校验实际落盘内容。
    if (valid && saveStage(where, request, "restarting")) {
        gate.reset();
        if (startAndWait(where, exited)) {
            if (!saveStage(where, request, "completed"))
                return false;
            if (portable) {
                gate = exclusive(mutexName(where, L"Updating"));
                if (gate)
                    portable->complete();
            }
            return true;
        }
        gate = exclusive(mutexName(where, L"Updating"));
    }
    // 安装程序可能已改变注册表及文件，此时只允许经过验证的便携版备份恢复。
    // 当前事务失败时绝不转入历史清理。日志位置相对安装目录，标识来自已核实的请求。
    if (portable) {
        const auto backup = "../" + utf8(portable->backup().filename().native());  ///< 相对安装目录记录完整备份名称。
        if (!gate || !exited || !directoryIdle(where)) {
            saveStage(where, request, "recoveryRequired", "busy backup=" + backup);
        } else if (!portable->rollback()) {
            saveStage(
                where,
                request,
                "recoveryRequired",
                plain(portable->backup(), true) ? "rollback backup=" + backup : "verify location=install-directory");
        } else if (!recoverOriginal(where, request, gate, "rolledBack", valid ? "health" : "version")) {
            saveStage(where, request, "recoveryRequired", "original location=install-directory");
        }
        return false;
    }
    saveStage(where,
              request,
              "recoveryRequired",
              result == Outcome::Modified ? "install"
              : valid                     ? "health"
                                          : "version");
    return false;
}

struct Session {
    HANDLE mapping;  ///< 主程序独占创建的共享映射。
    HANDLE ready;  ///< 就绪事件。
    HANDLE proceed;  ///< 正式退出前的最后确认。
    HANDLE cancel;  ///< 取消事件。
    HANDLE parent;  ///< 仅允许等待和查询。
    HANDLE ack;  ///< 已接受交接。

    /**
     * @brief 在独立助手中完整复查请求并等待主进程正常退出。
     */
    int run() const {
        View view(mapping);  ///< 独立复制请求后不再从共享映射读取路径。
        if (!view.data)
            return 1;
        const auto answer = [&](Status status) {  ///< 明确返回准备失败原因。
            view.data->status = status;
            SetEvent(ready);
            return 1;
        };
        const DWORD pid = GetProcessId(parent);  ///< 通过继承句柄识别父进程。
        const auto app = image(parent);  ///< 路径来自操作系统，不使用任意命令行。
        Request request;  ///< 本地只读副本。
        if (!directChild(pid) || _wcsicmp(app.filename().c_str(), L"easykiconverter.exe") ||
            !decode(*view.data, request) || !validateRequest(request))
            return answer(Status::Trust);
        const auto where = locate(app.parent_path());  ///< 每个安装目录独立协调。
        const auto worker = image(GetCurrentProcess());  ///< 助手位置必须在当前用户的受控事务目录。
        if (where.key.empty() || worker.parent_path() != where.records || !verifyPublisher(worker.native()))
            return answer(Status::Trust);
        UpdateLocks locks(where, pid);  ///< 两道锁和实例检查通过后才允许触碰切换记录。
        if (!locks)
            return answer(Status::Busy);
        auto& gate = locks.gate;  ///< 健康确认时仅临时释放目录入口。
        if (request.distribution == "portable" &&
            !recoverPortableSwap(where, request.distribution, locks, [&](const fs::path& path) {
                return validInstallation(path, request, true);
            })) {
            logSwapFailure(where, request);
            return answer(Status::Storage);
        }
        if (!validInstallation(where.directory, request, true))
            return answer(Status::Trust);
        const fs::path package(request.package);  ///< 整个安装过程保持文件和上级目录可读不可替换。
        Handle directory(CreateFileW(package.parent_path().c_str(),
                                     FILE_READ_ATTRIBUTES,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     nullptr,
                                     OPEN_EXISTING,
                                     FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
                                     nullptr));
        const auto file = readLocked(package);  ///< 独立复核大小和摘要。
        LARGE_INTEGER size{};  ///< 使用真实文件长度。
        if (!directory || !file || !GetFileSizeEx(file.get(), &size) ||
            static_cast<std::uint64_t>(size.QuadPart) != request.size || fileDigest(file.get()) != request.digest)
            return answer(Status::Invalid);
        std::unique_ptr<Portable> portable;  ///< 失败时仅清理本次展开且摘要匹配的文件。
        if (request.distribution == "portable") {
            portable = std::make_unique<Portable>(where, request.transactionId, locks);
            if (!portable->prepare(file.get()))
                return answer(Status::Storage);
            if (!validInstallation(portable->stage(), request, false))
                return answer(Status::Trust);
        } else if (!verifyPublisher(request.package)) {
            return answer(Status::Trust);
        }
        if (WaitForSingleObject(cancel, 0) != WAIT_TIMEOUT)
            return answer(Status::Cancelled);
        if (!saveStage(where, request, "preparing"))
            return answer(Status::Storage);
        view.data->status = Status::Ready;
        const HANDLE decision[]{cancel, parent, proceed};  ///< 意外退出不能被解释为安装授权。
        if (!SetEvent(ready) || WaitForMultipleObjects(3, decision, FALSE, exitTimeout) != WAIT_OBJECT_0 + 2 ||
            !SetEvent(ack)) {
            saveStage(where, request, "cancelled", "handshake");
            return 1;
        }
        const HANDLE closing[]{cancel, parent};  ///< 只有收到提交并确认父进程正常退出才执行安装。
        DWORD exitCode = 1;  ///< 崩溃不继续安装。
        if (WaitForMultipleObjects(2, closing, FALSE, exitTimeout) != WAIT_OBJECT_0 + 1 ||
            !GetExitCodeProcess(parent, &exitCode) || exitCode != 0) {
            saveStage(where, request, "cancelled", "exit");
            return 1;
        }
        if (execute(where, request, gate, portable.get()))
            return 0;
        if (transactionState(where) == "recoveryRequired" || transactionState(where) == "failed")
            MessageBoxW(nullptr,
                        L"升级未完成，请检查安装目录和更新日志，必要时手动修复。\nUpdate incomplete. Check the "
                        L"installation directory and update log before repairing.",
                        L"EasyKiConverter",
                        MB_ICONWARNING);
        return 1;
    }
};
}  // namespace
}  // namespace EasyKiConverter::Install::Native

/**
 * @brief 助手仅接收六个私有继承句柄，不提供命令行安装功能。
 */
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    int count = 0;  ///< 系统解析的参数个数。
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);  ///< 只有固定数量的十进制句柄。
    HANDLE objects[6]{};  ///< 全部由父进程显式列入白名单。
    bool valid = args && count == 7;  ///< 缺失或多余的参数直接拒绝。
    for (int index = 0; valid && index < 6; ++index) {
        wchar_t* end = nullptr;  ///< 完整解析每个编号。
        const auto value = wcstoull(args[index + 1], &end, 10);  ///< 仅用于识别本进程句柄。
        DWORD flags{};  ///< 句柄必须确为可继承的有效对象。
        objects[index] = reinterpret_cast<HANDLE>(value);
        valid = value && end && !*end && GetHandleInformation(objects[index], &flags) &&
                (flags & HANDLE_FLAG_INHERIT) && SetHandleInformation(objects[index], HANDLE_FLAG_INHERIT, 0);
    }
    LocalFree(args);
    if (!valid)
        return 1;
    try {
        const EasyKiConverter::Install::Native::Session session{
            objects[0], objects[1], objects[2], objects[3], objects[4], objects[5]};  ///< 进程退出时由内核关闭。
        return session.run();
    } catch (...) {
        return 1;
    }
}
