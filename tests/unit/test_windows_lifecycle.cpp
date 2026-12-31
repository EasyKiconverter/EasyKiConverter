/**
 * @file test_windows_lifecycle.cpp
 * @brief 在一次性目录验证多进程实例锁、私有握手、健康检查、事务和便携文件恢复。
 */
#include "update/WindowsPortable.h"

#include <cstdio>
#include <stdexcept>
#include <string>

using namespace EasyKiConverter::Install;
using namespace EasyKiConverter::Install::Native;

namespace {
#define REQUIRE(expression)                                                                                     \
    do {                                                                                                        \
        if (!(expression))                                                                                      \
            throw std::runtime_error(std::string(#expression) + " at " + std::to_string(__LINE__) + " win32 " + \
                                     std::to_string(GetLastError()));                                           \
    } while (false)

enum class Child : DWORD { Wait, Accept, Error, NoAnswer, Exit, Register, Reject, Compete };

/**
 * @brief 测试子进程仅模拟交接事件，不能调用安装逻辑。
 */
int participant(char** args) {
    HANDLE objects[6]{};  ///< 与生产助手相同的显式继承白名单。
    for (int index = 0; index < 6; ++index)
        objects[index] = reinterpret_cast<HANDLE>(std::stoull(args[index + 1]));
    View shared(objects[0]);  ///< 由父进程传递的无名称映射。
    REQUIRE(shared.data && GetProcessId(objects[4]));
    const Child mode = static_cast<Child>(shared.data->schema);  ///< 测试分支不编译到生产二进制。
    if (mode == Child::Exit)
        return 0;
    if (mode == Child::NoAnswer) {
        REQUIRE(WaitForSingleObject(objects[3], 10000) == WAIT_OBJECT_0);
        return 0;
    }
    bool accepted = true;  ///< 真实运行登记需要对应安装目录未被锁定。
    if (mode == Child::Register || mode == Child::Reject)
        accepted = enterApplication();
    if (mode == Child::Compete) {
        const auto where = locate(image(GetCurrentProcess()).parent_path().parent_path() /
                                  "portable");  ///< 另一个助手争用相同的安装位置。
        UpdateLocks locks(where, GetProcessId(objects[4]));  ///< 首个助手持有事务时必须失败。
        accepted = static_cast<bool>(locks);
    }
    shared.data->status = !accepted ? Status::Busy : mode == Child::Error ? Status::Invalid : Status::Ready;
    REQUIRE(SetEvent(objects[1]));
    const HANDLE decision[]{objects[3], objects[2]};  ///< 显式提交或取消。
    const auto event = WaitForMultipleObjects(2, decision, FALSE, 10000);  ///< 子进程不无限等待。
    if (event == WAIT_OBJECT_0 + 1) {
        REQUIRE(mode == Child::Accept && SetEvent(objects[5]));
        REQUIRE(WaitForSingleObject(objects[3], 10000) == WAIT_OBJECT_0);
    } else
        REQUIRE(event == WAIT_OBJECT_0);
    return 0;
}

/**
 * @brief 私有协议测试对象，析构时不终止其他用户进程。
 */
struct Peer {
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE};  ///< 允许定向继承。
    Handle mapping{CreateFileMappingW(INVALID_HANDLE_VALUE,
                                      &security,
                                      PAGE_READWRITE,
                                      0,
                                      sizeof(Envelope),
                                      nullptr)};  ///< 一次性映射。
    Handle ready{CreateEventW(&security, TRUE, FALSE, nullptr)};  ///< 就绪通知。
    Handle commit{CreateEventW(&security, TRUE, FALSE, nullptr)};  ///< 请求交接。
    Handle stop{CreateEventW(&security, TRUE, FALSE, nullptr)};  ///< 取消并结束测试子进程。
    Handle parent{
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, GetCurrentProcessId())};  ///< 父进程身份。
    Handle ack{CreateEventW(&security, TRUE, FALSE, nullptr)};  ///< 接受交接。
    Handle child;  ///< 独立子进程。
    View data{mapping.get()};  ///< 共享就绪结果。

    /**
     * @brief 通过生产使用的继承白名单启动隔离测试进程。
     */
    void launch(const fs::path& file, Child mode) {
        REQUIRE(data.data);
        data.data->schema = static_cast<DWORD>(mode);
        HANDLE objects[]{
            mapping.get(), ready.get(), commit.get(), stop.get(), parent.get(), ack.get()};  ///< 只传递这六个句柄。
        child = launchPrivate(file, objects);
        for (auto object : objects) {
            DWORD flags = 0;  ///< 原始句柄不能被无关进程继承。
            REQUIRE(GetHandleInformation(object, &flags) && !(flags & HANDLE_FLAG_INHERIT));
        }
    }

    /**
     * @brief 在测试时限内读取助手响应，避免轮询等待。
     */
    std::string wait(DWORD timeout = 10000) const {
        return awaitReady(*data.data, stop.get(), ready.get(), child.get(), timeout);
    }

    ~Peer() {
        SetEvent(stop.get());
        if (child)
            WaitForSingleObject(child.get(), 10000);
    }
};

/**
 * @brief 同目录多开允许，升级时拒绝新增实例，不阻止不同安装副本。
 */
void instances(const fs::path& root) {
    const auto self = image(GetCurrentProcess());  ///< 当前模拟主程序。
    const auto other = root / "other" / "easykiconverter.exe";  ///< 另一安装目录。
    const auto where = locate(self.parent_path());  ///< 真实实例键。
    REQUIRE(enterApplication() && inspectInstances());
    {
        Peer peer;  ///< 普通同目录现有实例。
        peer.launch(self, Child::Register);
        REQUIRE(peer.wait().empty());
        REQUIRE(!inspectInstances());
        UpdateLocks denied(where, GetCurrentProcessId());  ///< 同目录第二个实例阻止恢复。
        REQUIRE(!denied);
    }
    REQUIRE(inspectInstances());
    {
        Peer isolated;  ///< 独立安装的多开不互斥。
        isolated.launch(other, Child::Register);
        REQUIRE(isolated.wait().empty() && inspectInstances());
        for (const auto lock : {L"Updating", L"Installing"}) {
            auto gate = exclusive(mutexName(where, lock));  ///< 交接和安装器的两道写入锁。
            REQUIRE(gate);
            Peer blocked;  ///< 不能在更换文件期间启动同目录的旧软件。
            blocked.launch(self, Child::Reject);
            REQUIRE(blocked.wait() == "busy");
            Peer free;  ///< 其他目录保持可启动。
            free.launch(other, Child::Register);
            REQUIRE(free.wait().empty());
        }
        auto transaction = exclusive(mutexName(where, L"Transaction"));  ///< 只允许一个安装事务。
        REQUIRE(transaction && !exclusive(mutexName(where, L"Transaction")) && !inspectInstances());
    }
    REQUIRE(inspectInstances());
    std::puts("PASS instances: concurrent, independent directories, writer gates, transaction");
}

/**
 * @brief 覆盖无响应、异常退出、拒绝请求、明确提交、取消及真实助手不信任空请求。
 */
void handshake(const fs::path& root) {
    const auto self = image(GetCurrentProcess());  ///< 启动同一测试程序作为对端。
    for (const auto mode : {Child::Accept, Child::Error, Child::NoAnswer, Child::Exit, Child::Wait}) {
        Peer peer;  ///< 每一轮重新分配私有映射和事件。
        peer.launch(self, mode);
        REQUIRE(peer.child);
        if (mode == Child::Accept) {
            REQUIRE(peer.wait().empty());
            REQUIRE(SetEvent(peer.commit.get()));
            REQUIRE(WaitForSingleObject(peer.ack.get(), 10000) == WAIT_OBJECT_0);
        } else if (mode == Child::Error)
            REQUIRE(peer.wait() == "invalid");
        else if (mode == Child::NoAnswer)
            REQUIRE(peer.wait(15) == "timeout");
        else if (mode == Child::Exit)
            REQUIRE(peer.wait() == "launch");
        else {
            REQUIRE(SetEvent(peer.stop.get()));
            REQUIRE(peer.wait() == "cancelled");
        }
    }
    Peer missing;  ///< 程序不存在。
    missing.launch(root / "missing.exe", Child::Wait);
    REQUIRE(!missing.child);
    Peer real;  ///< 实际助手必须在父进程退出前明确拒绝缺失签名和内容的请求。
    real.launch(root / "worker.exe", Child::Accept);
    REQUIRE(real.wait() == "trust");
    REQUIRE(WaitForSingleObject(real.child.get(), 10000) == WAIT_OBJECT_0);
    Handoff cancelled;  ///< 已取消的准备绝不能提交。
    cancelled.cancel();
    REQUIRE(cancelled.prepare({}) == "cancelled" && !cancelled.commit());
    Handoff untrusted;  ///< 生产信任条件不做任何替换。
    REQUIRE(untrusted.prepare({}) == "trust" && !untrusted.commit());
    std::puts("PASS IPC: ready/ack, timeout, cancellation, missing worker, early exit, unsigned rejection");
}

/**
 * @brief 测试真实新进程进入健康状态及提前退出。
 */
void health(const fs::path& root) {
    const auto good = locate(root / "healthy");  ///< 健康进程等待测试释放。
    const auto bad = locate(root / "crash");  ///< 模拟启动失败。
    Handle stop(CreateEventW(nullptr, TRUE, FALSE, mutexName(good, L"StopTest").c_str()));  ///< 受控结束子进程。
    REQUIRE(stop);
    bool exited = false;  ///< 返回时子进程是否已经退出。
    REQUIRE(startAndWait(good, exited, 10000) && !exited);
    REQUIRE(SetEvent(stop.get()));
    REQUIRE(!startAndWait(bad, exited, 10000) && exited);
    std::puts("PASS health: live process, early exit");
}

/**
 * @brief 仅检查测试目录中的原子事务文件，不访问真实配置或日志。
 */
void transactions(const fs::path& root) {
    auto where = locate(root / "portable");  ///< 事务键对应隔离目录。
    where.records = root / "EasyKiConverter" / "Updates" / where.key;
    Request request;  ///< 事务模拟器不携带可执行目标。
    request.current = "3.1.15";
    request.target = "3.1.16";
    request.channel = "stable";
    request.distribution = "portable";
    request.digest = std::string(64, 'a');
    REQUIRE(!versionPolicy(request));
    request.minimumSequence = 10;
    REQUIRE(versionPolicy(request));
    request.target = "3.1.15";
    REQUIRE(!versionPolicy(request));
    request.target = "3.1.9";
    REQUIRE(!versionPolicy(request));
    request.explicitChoice = true;
    REQUIRE(versionPolicy(request));
    request.explicitChoice = false;
    request.target = "3.1.16";
    std::string id = "stale";  ///< 所有失败分支必须清空调用方遗留的标识。
    REQUIRE(transactionState(where, &id).empty() && id.empty());
    for (const auto invalid : {"",
                               "../backup",
                               "00000000-0000-0000-0000-000000000000",
                               "b54f6de3-87d3-4081-7ea3-f8f2d271b3d9",
                               "b54f6de3-87d3-4081-aea3-f8f2d271b3dZ"}) {
        request.transactionId = invalid;
        REQUIRE(!saveStage(where, request, "preparing"));
    }
    request.transactionId = "b54f6de3-87d3-4081-aea3-f8f2d271b3d9";
    REQUIRE(saveStage(where, request, "preparing"));
    REQUIRE(transactionState(where, &id) == "cancelled" && id == request.transactionId);
    REQUIRE(transactionState(where) == "cancelled");
    {
        auto lock = exclusive(mutexName(where, L"Transaction"));  ///< 模拟仍然运行的安装事务。
        REQUIRE(lock && transactionState(where) == "preparing");
        REQUIRE(saveStage(where, request, "installing"));
        REQUIRE(transactionState(where) == "installing");
    }
    REQUIRE(transactionState(where, &id) == "recoveryRequired" && id == request.transactionId);
    // 异常退出后重复读取结果稳定，提示去重由 UpdateBackup::remember 负责。
    REQUIRE(transactionState(where, &id) == "recoveryRequired" && id == request.transactionId);
    {
        auto lock = exclusive(mutexName(where, L"Transaction"));  ///< 事务标识覆盖健康回执前后的同一笔安装。
        REQUIRE(lock && saveStage(where, request, "restarting"));
        REQUIRE(transactionState(where, &id) == "restarting" && id == request.transactionId);
        REQUIRE(saveStage(where, request, "completed"));
        REQUIRE(transactionState(where, &id) == "completed" && id == request.transactionId);
    }
    REQUIRE(transactionState(where, &id) == "completed" && id == request.transactionId);
    for (const auto state : {"cancelled", "failed", "rolledBack", "completed"}) {
        REQUIRE(saveStage(where, request, state, "test"));
        REQUIRE(transactionState(where) == state);
    }
    REQUIRE(transactionState(where, &id) == "completed" && id == request.transactionId);
    const auto first = id;  ///< 连续重装相同包时，状态、版本与摘要均可能相同。
    request.transactionId = "a1cc21d8-6545-43a0-bffa-b15fe8724e60";
    REQUIRE(saveStage(where, request, "completed", "test"));
    REQUIRE(transactionState(where, &id) == "completed" && id == request.transactionId && id != first);
    std::string previousLog;  ///< 模拟追加日志，不更改已落盘的事务记录。
    REQUIRE(readSmall(where.records / "update.log", previousLog, 4096));
    REQUIRE(previousLog.find(first) != std::string::npos && previousLog.find(id) != std::string::npos);
    REQUIRE(atomicWrite(where.records / "update.log", previousLog + "rotated\n"));
    REQUIRE(transactionState(where, &id) == "completed" && id == request.transactionId);
    const std::string fields = "3.1.15\n3.1.16\nportable\nstable\n" + request.digest + "\n99\n\n";  ///< 旧版事务字段。
    REQUIRE(atomicWrite(where.records / "transaction.txt", "completed\n1\n" + fields));
    REQUIRE(transactionState(where, &id) == "completed" && id.rfind("legacy-", 0) == 0 && id.size() == 71);
    const auto legacy = id;  ///< 旧事务复读不依赖日志修改时间。
    REQUIRE(transactionState(where, &id) == "completed" && id == legacy);
    REQUIRE(atomicWrite(where.records / "transaction.txt", "completed\n2\n../invalid\n" + fields));
    REQUIRE(transactionState(where, &id) == "recoveryRequired" && id.empty());
    REQUIRE(atomicWrite(where.records / "transaction.txt", "completed\n9\n"));
    REQUIRE(transactionState(where) == "recoveryRequired");
    REQUIRE(atomicWrite(where.records / "transaction.txt", "completed\n1\n"));
    REQUIRE(transactionState(where) == "recoveryRequired");
    request.current = "3.1.16-dev.20261224.101+git.123456abcdef";
    request.target = "3.1.16-dev.20261224.102+git.678901abcdef";
    request.channel = "nightly";
    REQUIRE(versionPolicy(request));
    request.channel = "stable";
    REQUIRE(!versionPolicy(request));
    request.current = "3.2-rc1";
    request.target = "3.2-rc2";
    request.channel = "beta";
    REQUIRE(versionPolicy(request));
    std::string log;  ///< 仅记录固定的版本与状态。
    REQUIRE(readSmall(where.records / "update.log", log, 4096) && log.find("3.1.15 -> 3.1.16") != std::string::npos);
    std::puts("PASS transaction: interruption, cancellation, failure, rollback, completion, malformed record");
}

/**
 * @brief 核实临时主程序版本以及配置、历史和导出内容均符合预期。
 */
void unchanged(const fs::path& path, const std::string& version) {
    std::string value;  ///< 原版本值及额外文件内容。
    REQUIRE(readSmall(path / "easykiconverter.exe", value, 64) && value == version);
    for (const auto name : {"config.json", "history.json", "exports/chip.kicad_sym"})
        REQUIRE(readSmall(path / name, value, 64) && value == "user");
}

/**
 * @brief 生成自校验通过的受管文件清单，用于模拟交付目录。
 * @param path 含必需文件的安装目录。
 */
void writeInventory(const fs::path& path) {
    std::string manifest;  ///< 摘要清单正文，逐行由摘要和相对路径组成。
    for (const auto* name :
         {L"easykiconverter.exe", L"easyki-update-worker.exe", L"easyki-log-worker.exe", L"distribution.json"}) {
        auto file = readLocked(path / name);  ///< 按真实文件内容计算摘要。
        REQUIRE(file);
        const auto digest = fileDigest(file.get());  ///< 与生产清单一致的 SHA-256。
        REQUIRE(!digest.empty());
        std::string relative;  ///< 清单中的 ASCII 相对路径。
        for (const wchar_t* c = name; *c; ++c)
            relative += static_cast<char>(*c);
        manifest += digest + "  " + relative + "\n";
    }
    REQUIRE(atomicWrite(path / "EasyKiConverter.files", manifest));
}

/**
 * @brief 模拟两次改名之间进程中断的残留，验证自动还原、残留回收和安全失败。
 * @param path 临时安装目录。
 */
void swapRecovery(const Location& where, const UpdateLocks& locks, const std::string& id) {
    const auto& path = where.directory;  ///< 固定的测试目录。
    const auto record = where.records / "portable.swap";  ///< 独立的中断事务记录。
    const auto verify = [](const fs::path& dir) {
        std::string version;  ///< 文本夹具只模拟指定版本，生产由发布者和 PE 身份判定。
        return readSmall(dir / "easykiconverter.exe", version, 64) && version == "3.1.15";
    };
    const auto recover = [&] { return recoverPortableSwap(where, "portable", locks, verify); };  ///< 执行生产恢复分支。
    const auto journal = [&](const fs::path& old, const fs::path& next) {
        Inventory before, after;  ///< 显式记录对应两份清单的摘要。
        REQUIRE(loadInventory(old, before) && loadInventory(next, after));
        REQUIRE(atomicWrite(
            record,
            id + "\n" + before.at(L"EasyKiConverter.files") + "\n" + after.at(L"EasyKiConverter.files") + "\n"));
    };
    std::string manifest;  ///< 原始清单内容，破坏场景后必须恢复。
    REQUIRE(readSmall(path / "EasyKiConverter.files", manifest, 8 << 20));
    // 场景一：断电发生在两次改名之间，主目录消失，只剩备份和半成品暂存。
    Request completed;  ///< 只有已健康完成的对应事务能清理这份旧版。
    completed.current = "3.1.14";
    completed.target = "3.1.15";
    completed.channel = "stable";
    completed.distribution = "portable";
    completed.digest = std::string(64, 'a');
    completed.transactionId = id;
    journal(path, path);
    const auto backup = fs::path(path.native() + L".easyki-" + wide(id) + L".old");  ///< 第一次改名后的备份残留。
    const auto stage = fs::path(path.native() + L".easyki-" + wide(id) + L".new");  ///< 尚未接管的暂存残留。
    REQUIRE(MoveFileExW(path.c_str(), backup.c_str(), MOVEFILE_WRITE_THROUGH));
    REQUIRE(CreateDirectoryW(stage.c_str(), nullptr));
    REQUIRE(atomicWrite(stage / "partial.bin", "incomplete"));  ///< 无有效清单的半成品。
    REQUIRE(recoverPortableSwap(where, "installer", locks, verify));
    REQUIRE(!plain(path, true) && plain(backup, true) && plain(record, false));
    REQUIRE(!recover());  ///< 缺少匹配的事务证据，禁止接管归属不明的目录。
    REQUIRE(!plain(path, true) && plain(backup, true) && plain(record, false));
    REQUIRE(saveStage(where, completed, "installing"));
    REQUIRE(recover());
    REQUIRE(plain(path, true));  ///< 主目录已由备份还原。
    unchanged(path, "3.1.15");
    REQUIRE(!plain(backup, true));  ///< 备份被接管还原。
    REQUIRE(plain(stage, true));  ///< 无法确认归属的半成品保留。
    REQUIRE(DeleteFileW((stage / "partial.bin").c_str()) && RemoveDirectoryW(stage.c_str()));
    // 场景二：主目录完好时只回收自校验通过的残留，不符合命名约定的目录不触碰。
    const auto stale = backup;  ///< 模拟遗留的旧版备份。
    REQUIRE(CreateDirectoryW(stale.c_str(), nullptr));
    for (const auto* name :
         {L"easykiconverter.exe", L"easyki-update-worker.exe", L"easyki-log-worker.exe", L"distribution.json"})
        REQUIRE(atomicWrite(stale / name, "stale"));
    writeInventory(stale);
    const auto user = fs::path(path.native() + L".easyki-user.old");  ///< 不符合命名约定的目录。
    REQUIRE(CreateDirectoryW(user.c_str(), nullptr));
    journal(stale, path);
    REQUIRE(!recover() && plain(stale, true));
    const auto parked = fs::path(backup.native() + L".unrelated");  ///< 新版存在、旧版不在且无健康确认。
    REQUIRE(MoveFileExW(backup.c_str(), parked.c_str(), MOVEFILE_WRITE_THROUGH));
    REQUIRE(!recover() && plain(record, false));
    REQUIRE(MoveFileExW(parked.c_str(), backup.c_str(), MOVEFILE_WRITE_THROUGH));
    REQUIRE(saveStage(where, completed, "completed"));
    {
        Handle held(CreateFileW((backup / "EasyKiConverter.files").c_str(),
                                GENERIC_READ,
                                0,
                                nullptr,
                                OPEN_EXISTING,
                                0,
                                nullptr));  ///< 暂时占用上一事务的清单。
        REQUIRE(held && !recover());
        auto next = completed;  ///< 新请求的诊断不能覆盖旧事务的健康凭据。
        next.transactionId = "a54f6de3-87d3-4081-aea3-f8f2d271b3da";
        REQUIRE(logSwapFailure(where, next));
        std::string previous;  ///< 再次恢复依然使用原始事务。
        REQUIRE(transactionState(where, &previous) == "completed" && previous == id);
    }
    REQUIRE(!recoverPortableSwap(where, "portable", locks, [](const fs::path&) { return false; }));
    REQUIRE(plain(stale, true));
    REQUIRE(recover());
    REQUIRE(plain(path, true) && !plain(stale, true));  ///< 已验证残留被回收。
    REQUIRE(plain(user, true));  ///< 非约定命名保持不动。
    REQUIRE(RemoveDirectoryW(user.c_str()));
    // 场景三：备份清单损坏时拒绝还原，也不删除任何残留。
    journal(path, path);
    const auto broken = backup;  ///< 模拟损坏的备份残留。
    REQUIRE(MoveFileExW(path.c_str(), broken.c_str(), MOVEFILE_WRITE_THROUGH));
    REQUIRE(atomicWrite(broken / "EasyKiConverter.files", "corrupt"));
    REQUIRE(!recover());
    REQUIRE(!plain(path, true) && plain(broken, true));  ///< 安全失败：不还原也不误删。
    REQUIRE(MoveFileExW(broken.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH));
    REQUIRE(atomicWrite(path / "EasyKiConverter.files", manifest));  ///< 恢复原始清单供后续用例使用。
    unchanged(path, "3.1.15");
    // 场景四：还原目标被占用导致还原失败时，备份不得被清理循环误删。
    const auto blocked = backup;  ///< 还原来源备份。
    REQUIRE(MoveFileExW(path.c_str(), blocked.c_str(), MOVEFILE_WRITE_THROUGH));
    REQUIRE(atomicWrite(path, "occupied"));  ///< 同名普通文件占住还原目标。
    REQUIRE(!recover());
    REQUIRE(plain(blocked, true));  ///< 还原失败时备份完整保留，绝不清理。
    REQUIRE(DeleteFileW(path.c_str()) && MoveFileExW(blocked.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH));
    unchanged(path, "3.1.15");
    REQUIRE(recover());
    std::puts(
        "PASS portable: swap crash recovery, scoped debris cleanup, corrupted backup kept, failed restore keeps "
        "backup");
}

/**
 * @brief 用真实压缩包执行原位重装、升级、指定降级、失败回滚和受控清理。
 */
void packages(const fs::path& root) {
    const auto path = root / "portable";  ///< 临时安装目录。
    unchanged(path, "3.1.15");
    auto where = locate(path);  ///< 测试记录限制在临时目录。
    where.records = root / "EasyKiConverter" / "Updates" / where.key;
    REQUIRE(makeRecords(where));
    const std::string id = "a54f6de3-87d3-4081-aea3-f8f2d271b3d9";  ///< 模拟中断事务。
    UpdateLocks locks(where, GetCurrentProcessId());  ///< 与生产一致的实例保护。
    REQUIRE(locks);
    swapRecovery(where, locks, id);
    for (const auto bad : {L"",
                           L"../escape",
                           L"file:ads",
                           L"file ",
                           L"a//b",
                           L"COM1.exe",
                           L"NUL",
                           L"q/.",
                           L"C:/file",
                           L"\\\\server\\share",
                           L"path/aux.foo"})
        REQUIRE(!safeRelative(bad));
    for (const auto name : {"escape.zip", "alias.zip", "modified.zip", "link.zip"}) {
        auto zip = readLocked(root / name);  ///< 含不合法项的归档必须拒绝。
        Portable portable(where, id, locks);  ///< 初始化失败不影响原版。
        REQUIRE(zip && !portable.prepare(zip.get()));
        unchanged(path, "3.1.15");
    }
    auto next = readLocked(root / "next.zip");  ///< 测试升级包。
    auto previous = readLocked(root / "old.zip");  ///< 测试回退包。
    REQUIRE(next && previous);
    {
        Portable conflict(where, id, locks);  ///< 暂存文件被修改时禁止激活。
        REQUIRE(conflict.prepare(next.get()));
        REQUIRE(atomicWrite(conflict.stage() / "distribution.json", "user-edited"));
        REQUIRE(!conflict.activate());
        REQUIRE(conflict.originalPresent());
        REQUIRE(atomicWrite(path / "easyki-log-worker.exe", "tamper"));
        REQUIRE(!conflict.originalPresent());
        REQUIRE(atomicWrite(path / "easyki-log-worker.exe", "log"));
        REQUIRE(conflict.originalPresent());
        unchanged(path, "3.1.15");
    }
    {
        Portable restore(where, "b54f6de3-87d3-4081-aea3-f8f2d271b3db", locks);  ///< 启动失败时可恢复备份。
        REQUIRE(restore.prepare(next.get()) && restore.activate());
        unchanged(path, "3.1.16");
        REQUIRE(restore.rollback());
        unchanged(path, "3.1.15");
    }
    const auto history = fs::path(path.native() + L".easyki-13-14.old");  ///< 不允许选取其他事务的备份。
    const auto legacy = fs::path(path.native() + L".easyki-15-16.old");  ///< 多个有效历史版本仍需保留。
    for (const auto& copy : {history, legacy})
        fs::copy(path, copy, fs::copy_options::recursive);
    {
        Portable failed(where, "b54f6de3-87d3-4081-aea3-f8f2d271b3da", locks);  ///< 模拟健康检查失败后新版被锁定。
        REQUIRE(failed.prepare(next.get()));
        {
            Peer competitor;  ///< 与第一个助手持有相同安装目录的并发进程。
            competitor.launch(image(GetCurrentProcess()), Child::Compete);
            REQUIRE(competitor.wait() == "busy");
            UpdateLocks denied(where, GetCurrentProcessId());  ///< 无锁时不可清理活跃暂存。
            REQUIRE(!denied && !recoverPortableSwap(where, "portable", denied, [](const fs::path&) { return true; }));
            unchanged(path, "3.1.15");
            REQUIRE(plain(failed.stage() / "EasyKiConverter.files", false));
        }
        REQUIRE(failed.activate());
        Request pending;  ///< 模拟已完成切换、尚未收到健康确认的事务。
        pending.current = "3.1.15";
        pending.target = "3.1.16";
        pending.distribution = "portable";
        pending.channel = "stable";
        pending.digest = std::string(64, 'a');
        pending.transactionId = "b54f6de3-87d3-4081-aea3-f8f2d271b3da";
        REQUIRE(saveStage(where, pending, "restarting"));
        REQUIRE(atomicWrite(failed.backup() / "keep.txt", "user-backup"));
        const auto intact = [&] {
            Inventory files;  ///< 逐项核对唯一可用备份仍与清单一致。
            REQUIRE(loadInventory(failed.backup(), files));
            unchanged(failed.backup(), "3.1.15");
        };
        const auto hold = [](const fs::path& dir) {
            return Handle(CreateFileW(dir.c_str(),
                                      GENERIC_READ,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr,
                                      OPEN_EXISTING,
                                      FILE_FLAG_BACKUP_SEMANTICS,
                                      nullptr));
        };  ///< 不共享删除权的真实目录句柄。
        {
            auto held = hold(path);  ///< 占用新版主目录导致第一步改名失败。
            REQUIRE(held && !failed.rollback());
            intact();
            REQUIRE(!recoverPortableSwap(where, "portable", locks, [](const fs::path&) { return true; }));
            intact();
        }
        std::string manifest;  ///< 损坏清单与缺失文件时不挪动未知目录。
        REQUIRE(readSmall(path / "EasyKiConverter.files", manifest, 8 << 20));
        REQUIRE(atomicWrite(path / "EasyKiConverter.files", "bad") && !failed.rollback());
        intact();
        REQUIRE(atomicWrite(path / "EasyKiConverter.files", manifest));
        REQUIRE(DeleteFileW((path / "easykiconverter.exe").c_str()) && !failed.rollback());
        intact();
        REQUIRE(atomicWrite(path / "easykiconverter.exe", "3.1.99") && !failed.rollback());
        intact();
        REQUIRE(atomicWrite(path / "easykiconverter.exe", "3.1.16"));
        {
            auto held = hold(failed.backup());  ///< 第一次改名成功，旧版本因占用无法还原。
            REQUIRE(held && !failed.rollback());
            unchanged(path, "3.1.16");
            intact();
        }
        REQUIRE(failed.rollback());
        unchanged(path, "3.1.15");
        REQUIRE(!plain(failed.stage() / "EasyKiConverter.files", false));
        REQUIRE(plain(path / "keep.txt", false));
    }
    unchanged(history, "3.1.15");
    unchanged(legacy, "3.1.15");
    int serial = 0;  ///< 每次安装使用新事务路径，不接管用户留下的文件。
    for (const auto archive : {next.get(), next.get(), previous.get(), next.get()}) {
        Portable swap(
            where, id.substr(0, 35) + std::to_string(++serial), locks);  ///< 连续切换不会错误接管新旧版本中的用户文件。
        REQUIRE(swap.prepare(archive) && swap.activate());
        swap.complete();
        unchanged(path, archive == next.get() ? "3.1.16" : "3.1.15");
    }
    Inventory inventory;  ///< 验证依据限于受管条目。
    REQUIRE(loadInventory(path, inventory));
    REQUIRE(atomicWrite(path / "distribution.json", "modified-after-install"));
    REQUIRE(CreateHardLinkW((root / "hard-link").c_str(), (path / "easyki-log-worker.exe").c_str(), nullptr));
    auto held = readLocked(path / "easyki-update-worker.exe");  ///< 被占用文件不能删除。
    REQUIRE(held);
    cleanupInventory(path, inventory);
    REQUIRE(!plain(path / "easykiconverter.exe", false));
    REQUIRE(plain(path / "distribution.json", false) && plain(path / "easyki-log-worker.exe", false));
    REQUIRE(plain(path / "easyki-update-worker.exe", false) && plain(path / "config.json", false));
    std::puts(
        "PASS portable: malformed ZIPs, staged tampering, activate, rollback, reinstall, downgrade, repeat, preserve "
        "extras, scoped cleanup");
}
}  // namespace

/**
 * @brief 仅由 Python 临时目录驱动；测试对端不执行安装器或用户程序。
 */
int main(int argc, char** argv) {
    try {
        if (argc == 7)
            return participant(argv);
        if (argc == 1) {
            const auto where =
                locate(image(GetCurrentProcess()).parent_path());  ///< 健康模拟器按自身映像区分成功与失败。
            if (where.directory.filename() != "healthy" || !enterApplication())
                return 2;
            Handle release(
                OpenEventW(SYNCHRONIZE, FALSE, mutexName(where, L"StopTest").c_str()));  ///< 等待父进程完成验证。
            REQUIRE(release);
            reportHealthy();
            return WaitForSingleObject(release.get(), 10000) == WAIT_OBJECT_0 ? 0 : 3;
        }
        REQUIRE(argc == 2 && std::string(argv[1]) == "suite");
        const auto root = fs::current_path();  ///< 由测试夹具创建的一次性工作区。
        REQUIRE(image(GetCurrentProcess()).parent_path() == root / "instance" && plain(root / "worker.exe", false));
        instances(root);
        handshake(root);
        health(root);
        transactions(root);
        packages(root);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
