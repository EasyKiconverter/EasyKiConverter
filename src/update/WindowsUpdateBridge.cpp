/**
 * @file WindowsUpdateBridge.cpp
 * @brief 进程启动登记、助手生命周期以及只向指定子进程继承的握手协议。
 */
#include "WindowsNative.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <shellapi.h>
#include <sstream>

namespace EasyKiConverter::Install {
using namespace Native;

namespace {

/**
 * @brief 仅内部日志协议的子进程可延迟到主程序正常退出阶段一起回收。
 */
bool isLogger() {
    int count{};  ///< 原生参数个数。
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);  ///< 启动 Qt 前解析内部标识。
    const bool logger =
        args && ((count == 2 && !wcscmp(args[1], L"--internal-log-writer")) ||
                 (count == 3 && !wcscmp(args[1], L"--internal-console-writer") &&
                  (!wcscmp(args[2], L"stdout") || !wcscmp(args[2], L"stderr"))));  ///< 严格匹配日志协议。
    LocalFree(args);
    return logger;
}

/**
 * @brief 先声明运行实例，再检查写入闸门。写入方的检查顺序相反。
 */
struct Registration {
    Handle running;  ///< 所有同目录进程共享该名称。
    Handle identity;  ///< 进程角色和进程号，支持正常多开。
    bool accepted{};  ///< 拒绝进入安装中的应用。

    Registration() {
        const auto where = locate(image(GetCurrentProcess()).parent_path());  ///< 不使用可伪造的启动目录参数。
        if (where.key.empty())
            return;
        const auto name = mutexName(where, L"Running");  ///< 同一目录共享运行标记。
        // 不申请其他进程对象的全部权限，允许不同权限的用户同时运行。
        running.reset(CreateMutexExW(nullptr, name.c_str(), 0, SYNCHRONIZE));
        const auto mode = isLogger() ? L"Logger." : L"Instance.";  ///< 运行角色。
        identity = exclusive(mutexName(where, mode + std::to_wstring(GetCurrentProcessId())));
        accepted = running && identity && !occupied(mutexName(where, L"Updating")) &&
                   !occupied(mutexName(where, L"Installing"));
    }
};

/**
 * @brief 有界复制完整字段，禁止通过空字符截断请求。
 */
template <typename T, std::size_t N>
bool assign(T (&to)[N], const std::basic_string<T>& input) {
    if (input.empty() || input.size() >= N || input.find(T{}) != std::basic_string<T>::npos)
        return false;
    std::copy(input.begin(), input.end(), to);
    to[input.size()] = 0;
    return true;
}

/**
 * @brief 将已审查的本地请求复制到子进程独占的有界映射。
 */
bool pack(Envelope& data, const Request& request) {
    data.schema = protocol;
    data.status = Status::Pending;
    data.size = request.size;
    data.minimumSequence = request.minimumSequence;
    data.explicitChoice = request.explicitChoice;
    return assign(data.transactionId, request.transactionId) && assign(data.package, request.package) &&
           assign(data.current, request.current) && assign(data.target, request.target) &&
           assign(data.channel, request.channel) && assign(data.distribution, request.distribution) &&
           assign(data.architecture, request.architecture) && assign(data.digest, request.digest) &&
           assign(data.manifest, request.manifest) && assign(data.signature, request.signature);
}

/**
 * @brief 只向界面传递固定的握手结果标识。
 */
std::string describe(Status status) {
    // 未识别的状态不得解释为准备成功。
    switch (status) {
        case Status::Ready:
            return {};
        case Status::Invalid:
            return "invalid";
        case Status::Trust:
            return "trust";
        case Status::Storage:
            return "storage";
        case Status::Busy:
            return "busy";
        case Status::Cancelled:
            return "cancelled";
        default:
            return "launch";
    }
}

}  // namespace

/**
 * @brief 仅将指定的私有句柄交给经过验证的安装助手。
 */
Handle Native::launchPrivate(const fs::path& worker, HANDLE (&objects)[6]) {
    std::array<Handle, 6> duplicates;  ///< 仅在创建指定进程的短窗口内可继承。
    HANDLE allowed[6]{};  ///< 原始控制句柄始终不允许其他工作进程继承。
    for (std::size_t i = 0; i < duplicates.size(); ++i) {
        if (!DuplicateHandle(
                GetCurrentProcess(), objects[i], GetCurrentProcess(), &allowed[i], 0, TRUE, DUPLICATE_SAME_ACCESS))
            return Handle();
        duplicates[i].reset(allowed[i]);
    }
    SIZE_T length{};  ///< 属性数组的必要空间。
    InitializeProcThreadAttributeList(nullptr, 1, 0, &length);
    std::vector<unsigned char> buffer(length);  ///< 保持到创建进程完成。
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());  ///< 继承白名单。
    if (!length || !InitializeProcThreadAttributeList(list, 1, 0, &length))
        return Handle();
    PROCESS_INFORMATION process{};  ///< 初始化失败时保持空句柄。
    STARTUPINFOEXW startup{};  ///< 仅通过扩展启动属性传递内核对象。
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = list;
    std::wstring args = L"\"easyki-update-worker.exe\"";  ///< 只有十进制句柄编号，日志中不出现下载地址。
    for (auto object : allowed)
        args += L" " + std::to_wstring(reinterpret_cast<std::uintptr_t>(object));
    if (UpdateProcThreadAttribute(
            list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, allowed, sizeof(allowed), nullptr, nullptr))
        CreateProcessW(worker.c_str(),
                       args.data(),
                       nullptr,
                       nullptr,
                       TRUE,
                       EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                       nullptr,
                       worker.parent_path().c_str(),
                       &startup.StartupInfo,
                       &process);
    DeleteProcThreadAttributeList(list);
    if (process.hThread)
        CloseHandle(process.hThread);
    return Handle(process.hProcess);
}

/**
 * @brief 区分取消、超时、助手退出和可信就绪响应。
 */
std::string Native::awaitReady(const Envelope& data, HANDLE cancel, HANDLE ready, HANDLE child, DWORD timeout) {
    const HANDLE wait[]{cancel, ready, child};  ///< 优先接收明确失败原因。
    const auto result = WaitForMultipleObjects(3, wait, FALSE, timeout);  ///< 只阻塞准备线程。
    if (result != WAIT_OBJECT_0 + 1)
        return result == WAIT_OBJECT_0 ? "cancelled" : result == WAIT_TIMEOUT ? "timeout" : "launch";
    const auto error = describe(data.status);  ///< 退出、超时和未识别的响应一律不退出主程序。
    if (!error.empty())
        return error;
    return WaitForSingleObject(child, 0) == WAIT_TIMEOUT ? "" : "launch";
}

/**
 * @brief 登记当前进程并在退出时由系统回收相关内核对象。
 */
bool enterApplication() {
    static Registration registration;  ///< 生命周期覆盖进程，异常退出也由系统清理。
    return registration.accepted;
}

/**
 * @brief 判定当前安装目录是否可以准备新的升级事务。
 */
bool inspectInstances() {
    const auto location = locate(image(GetCurrentProcess()).parent_path());  ///< 真实安装路径。
    return !location.key.empty() && !otherInstances(location, GetCurrentProcessId()) &&
           !occupied(mutexName(location, L"Transaction")) && !occupied(mutexName(location, L"Updating")) &&
           !occupied(mutexName(location, L"Installing"));
}

/**
 * @brief 主窗口进入事件循环后向启动助手报告进程就绪。
 */
void reportHealthy() {
    const auto where = locate(image(GetCurrentProcess()).parent_path());  ///< 本机目录和本进程号共同定位本次启动。
    const auto name = L"Local\\EasyKiConverter.Healthy." + where.key + L"." +
                      std::to_wstring(GetCurrentProcessId());  ///< 单次健康检查。
    Handle event(OpenEventW(EVENT_MODIFY_STATE, FALSE, name.c_str()));  ///< 普通启动时没有等待者。
    if (event)
        SetEvent(event.get());
}

/**
 * @brief 读取本程序目录的最近一次事务状态。
 */
std::string lastResult(std::string* transactionId) {
    return transactionState(locate(image(GetCurrentProcess()).parent_path()), transactionId);
}

/**
 * @brief 严格解析事务并区分尚在执行和异常中断的阶段。
 */
std::string Native::transactionState(const Location& where, std::string* transactionId) {
    if (transactionId)
        transactionId->clear();
    std::string data;  ///< 有界事务原文。
    if (where.key.empty())
        return {};
    const auto path = where.records / "transaction.txt";  ///< 损坏或不可读取的记录不得误判为成功。
    // 助手可能在读取期间写完最终状态并释放互斥锁，不能将刚读到的中间态误判为中断。
    const bool active = occupied(mutexName(where, L"Transaction"));  ///< 仅作为中间态的存活依据。
    if (!readTransaction(where, data))
        return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES ? "" : "recoveryRequired";
    std::istringstream input(data);  ///< 固定格式，不从记录读取命令或可执行路径。
    std::string state, schema;  ///< 事务阶段和格式版本。
    if (!std::getline(input, state) || !std::getline(input, schema) || (schema != "1" && schema != "2"))
        return "recoveryRequired";
    std::string id;  ///< 旧记录没有事务字段，必须按原来的格式读取。
    if (schema == "2" && (!std::getline(input, id) || !validTransactionId(id)))
        return "recoveryRequired";
    std::string current, target, type, channel, digest, ticks, reason;  ///< 校验所有字段，不能只信任第一行结果。
    if (!std::getline(input, current) || !std::getline(input, target) || !std::getline(input, type) ||
        !std::getline(input, channel) || !std::getline(input, digest) || !std::getline(input, ticks) ||
        !std::getline(input, reason) || input.peek() != std::char_traits<char>::eof() || current.empty() ||
        target.empty() || data.back() != '\n' || (type != "installer" && type != "portable") ||
        (channel != "stable" && channel != "beta" && channel != "nightly") || digest.size() != 64 ||
        digest.find_first_not_of("0123456789abcdef") != std::string::npos)
        return "recoveryRequired";
    std::uint64_t value{};  ///< 文件时间戳必须为有效正整数。
    const auto number = std::from_chars(ticks.data(), ticks.data() + ticks.size(), value);  ///< 拒绝截断或多余数据。
    if (number.ec != std::errc() || number.ptr != ticks.data() + ticks.size() || !value)
        return "recoveryRequired";
    if (transactionId)
        *transactionId = schema == "2" ? id : legacyTransactionId(data);
    if (state == "completed" || state == "rolledBack" || state == "failed" || state == "cancelled")
        return state;
    if (state == "preparing" || state == "installing" || state == "restarting") {
        if (active || occupied(mutexName(where, L"Transaction")))
            return state;
        return state == "preparing" ? "cancelled" : "recoveryRequired";
    }
    return "recoveryRequired";
}

/**
 * @brief 仅返回当前安装对应的受控日志文件路径。
 */
std::wstring logPath() {
    const auto where = locate(image(GetCurrentProcess()).parent_path());  ///< 当前记录位置。
    const auto file = where.records / "update.log";  ///< 固定文件名，不还原日志内的外部路径。
    if (where.key.empty() || !safeParents(file) || !plain(file, false))
        return {};
    return file.native();
}

/**
 * @brief 在没有升级任务时清理摘要和发布者均匹配的助手副本。
 */
void cleanupWorkers() {
    const auto where = locate(image(GetCurrentProcess()).parent_path());  ///< 当前安装目录对应的私有记录区。
    if (where.key.empty() || !safeParents(where.records) || !plain(where.records, true))
        return;
    auto lock = exclusive(mutexName(where, L"Cleanup"));  ///< 暂存、启动、清理之间串行访问。
    if (!lock || occupied(mutexName(where, L"Transaction")))
        return;
    std::error_code error;  ///< 清理失败不阻断启动。
    fs::directory_iterator files(where.records, error);  ///< 只枚举指定目录的直属文件。
    for (fs::directory_iterator end; !error && files != end; files.increment(error)) {
        const auto& path = files->path();  ///< 候选助手副本。
        const auto name = utf8(path.filename().native());  ///< 文件名包含完整预期摘要。
        if (name.size() == 75 && name.compare(0, 7, "worker-") == 0 && name.substr(71) == ".exe" &&
            equalsDigest(path, name.substr(7, 64)) && verifyPublisher(path.native()))
            removeOwned(path, name.substr(7, 64));
    }
}

struct Handoff::Impl {
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE};  ///< 仅临时副本允许指定子进程继承。
    Handle cancelEvent{CreateEventW(&attributes, TRUE, FALSE, nullptr)};  ///< 支持准备期间取消。
    Handle proceed{CreateEventW(&attributes, TRUE, FALSE, nullptr)};  ///< 显式提交后方可等待进程退出。
    Handle child;  ///< 安装助手的原始进程句柄。
    Handle ack{CreateEventW(&attributes, TRUE, FALSE, nullptr)};  ///< 确认助手已经接收提交。
    std::atomic<bool> begun{};  ///< 一次性请求。
    std::atomic<bool> ready{};  ///< 准备完成才允许提交。
    std::atomic<bool> committed{};  ///< 对象析构时不取消已提交请求。
};

Handoff::Handoff() : m_impl(std::make_unique<Impl>()) {}

Handoff::~Handoff() {
    cancel();
}

/**
 * @brief 仅通知尚未完成交接的助手放弃任务。
 */
void Handoff::cancel() {
    if (!m_impl->committed && m_impl->cancelEvent)
        SetEvent(m_impl->cancelEvent.get());
}

/**
 * @brief 启动受信助手并等待收到已经完成全部预检的就绪响应。
 */
std::string Handoff::prepare(const Request& request) {
    auto& self = *m_impl;  ///< 独立的单次请求状态。
    if (self.begun.exchange(true) || !self.cancelEvent || !self.proceed || !self.ack)
        return "launch";
    if (WaitForSingleObject(self.cancelEvent.get(), 0) != WAIT_TIMEOUT)
        return "cancelled";
    if (!validateRequest(request))
        return "trust";
    const auto where = locate(image(GetCurrentProcess()).parent_path());  ///< 从实际进程映像定位助手。
    if (!inspectInstances())
        return "busy";
    auto cleanup = exclusive(mutexName(where, L"Cleanup"));  ///< 防止正在创建的副本被误删。
    if (!cleanup || !makeRecords(where))
        return "storage";
    const auto source = where.directory / "easyki-update-worker.exe";  ///< 固定助手名称。
    const auto from = readLocked(source);  ///< 锁定源文件直至副本通过复核。
    if (!from || !verifyPublisher(source.native()))
        return "trust";
    const auto digest = fileDigest(from.get());  ///< 使用助手自己的摘要，不能取自外部路径。
    const auto worker = where.records / ("worker-" + digest + ".exe");  ///< 与安装目录完全分离。
    if (digest.empty() || (!CopyFileW(source.c_str(), worker.c_str(), TRUE) && GetLastError() != ERROR_FILE_EXISTS))
        return "storage";
    const auto locked = readLocked(worker);  ///< 保持锁定直至完成启动握手。
    if (!locked || fileDigest(locked.get()) != digest || !verifyPublisher(worker.native()))
        return "trust";
    Handle mapping(CreateFileMappingW(
        INVALID_HANDLE_VALUE, &self.attributes, PAGE_READWRITE, 0, sizeof(Envelope), nullptr));  ///< 无名称私有映射。
    Handle ready(CreateEventW(&self.attributes, TRUE, FALSE, nullptr));  ///< 子进程完成全部预检后发送。
    Handle parent(OpenProcess(
        PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, GetCurrentProcessId()));  ///< 避免 PID 回收竞态。
    if (!mapping || !ready || !parent)
        return "launch";
    View view(mapping.get());  ///< 只有显式发送的子进程持有同一映射。
    if (!view.data || !pack(*view.data, request))
        return "invalid";
    HANDLE objects[]{mapping.get(),
                     ready.get(),
                     self.proceed.get(),
                     self.cancelEvent.get(),
                     parent.get(),
                     self.ack.get()};  ///< 继承白名单。
    self.child = launchPrivate(worker, objects);
    if (!self.child)
        return "launch";
    // 即便被唤醒，助手提前结束也禁止主程序退出。
    const auto error = awaitReady(*view.data, self.cancelEvent.get(), ready.get(), self.child.get(), readyTimeout);
    if (!error.empty()) {
        cancel();
        return error;
    }
    self.ready = true;
    return {};
}

/**
 * @brief 确认助手仍存活并已收到正式交接请求。
 */
bool Handoff::commit() {
    auto& self = *m_impl;  ///< 仅提交一次。
    if (!self.ready.exchange(false) || WaitForSingleObject(self.child.get(), 0) != WAIT_TIMEOUT ||
        WaitForSingleObject(self.cancelEvent.get(), 0) != WAIT_TIMEOUT || !SetEvent(self.proceed.get()))
        return false;
    const HANDLE wait[]{self.cancelEvent.get(), self.child.get(), self.ack.get()};  ///< 子进程必须明确确认。
    if (WaitForMultipleObjects(3, wait, FALSE, 1500) != WAIT_OBJECT_0 + 2) {
        cancel();
        return false;
    }
    self.committed = true;
    return true;
}
}  // namespace EasyKiConverter::Install
