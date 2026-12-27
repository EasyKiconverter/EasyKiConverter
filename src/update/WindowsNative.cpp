/**
 * @file WindowsNative.cpp
 * @brief 安装前的文件可信性、受控路径、实例识别和原子事务。
 */
#include "WindowsNative.h"

#include "core/update/ManifestTrust.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <fstream>
#include <shlobj.h>
#include <softpub.h>
#include <sstream>
#include <string_view>
#include <tlhelp32.h>
#include <wintrust.h>

namespace EasyKiConverter::Install::Native {
namespace {
/**
 * @brief 统一采用 CNG，避免安装助手依赖被替换的动态库。
 */
struct Sha256 {
    BCRYPT_ALG_HANDLE algorithm{};  ///< SHA-256 算法提供者。
    BCRYPT_HASH_HANDLE hash{};  ///< 本次流式运算。

    Sha256() {
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0)
            BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0);
    }

    ~Sha256() {
        if (hash)
            BCryptDestroyHash(hash);
        if (algorithm)
            BCryptCloseAlgorithmProvider(algorithm, 0);
    }

    /**
     * @brief 按块累积同一文件的 SHA-256 摘要。
     */
    bool add(void* bytes, ULONG count) const {
        return hash && BCryptHashData(hash, static_cast<PUCHAR>(bytes), count, 0) >= 0;
    }

    /**
     * @brief 输出完整十六进制摘要，系统调用失败时返回空串。
     */
    std::string finish() const {
        unsigned char result[32]{};  ///< 二进制摘要。
        return hash && BCryptFinishHash(hash, result, sizeof(result), 0) >= 0 ? hex(result, sizeof(result)) : "";
    }
};

}  // namespace

/**
 * @brief 原子替换不使用可预测的临时文件名。
 */
std::wstring randomId() {
    unsigned char bytes[16]{};  ///< 本机密码学随机数。
    if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
        return {};
    return wide(hex(bytes, sizeof(bytes)));
}

namespace {
/**
 * @brief 与 Inno Setup 的 Lowercase 和 GetSHA256OfUnicodeString 使用同样的 UTF-16 字节。
 */
std::wstring directoryKey(const fs::path& path) {
    auto text = path.native();  ///< 不带末尾分隔符的绝对目录。
    if (text.empty() || !CharLowerBuffW(text.data(), static_cast<DWORD>(text.size())))
        return {};
    Sha256 algorithm;  ///< 仅用于构造命名内核对象。
    if (!algorithm.add(text.data(), static_cast<ULONG>(text.size() * sizeof(wchar_t))))
        return {};
    return wide(algorithm.finish());
}

/**
 * @brief 防止跨权限安装后以管理员权限重启普通应用。
 */
bool elevated() {
    HANDLE raw{};  ///< 当前进程令牌的初始句柄。
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw))
        return true;
    Handle token(raw);  ///< 查询结束后自动释放。
    TOKEN_ELEVATION elevation{};  ///< 当前令牌是否已提升。
    DWORD length = 0;  ///< 返回值实际长度。
    return !GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation), &length) ||
           elevation.TokenIsElevated;
}
}  // namespace

/**
 * @brief 将 Windows 字符串严格转换为协议中的 UTF-8。
 */
std::string utf8(const std::wstring& input) {
    const int length = static_cast<int>(input.size());  ///< UTF-16 单元数。
    const int count = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, input.data(), length, nullptr, 0, nullptr, nullptr);  ///< 字节数。
    std::string result(count, 0);  ///< 无效字符不能被静默替换。
    if (!count || !WideCharToMultiByte(
                      CP_UTF8, WC_ERR_INVALID_CHARS, input.data(), length, result.data(), count, nullptr, nullptr))
        return {};
    return result;
}

/**
 * @brief 将 UTF-8 名称严格转换为 Windows 路径，拒绝无效字节。
 */
std::wstring wide(const std::string& input) {
    const int length = static_cast<int>(input.size());  ///< 字节数。
    const int count =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), length, nullptr, 0);  ///< UTF-16 单元数。
    std::wstring result(count, 0);  ///< 严格拒绝畸形 UTF-8。
    if (!count || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), length, result.data(), count))
        return {};
    return result;
}

/**
 * @brief 按从高到低的半字节顺序编码原始摘要。
 */
std::string hex(const unsigned char* data, std::size_t size) {
    constexpr char alphabet[] = "0123456789abcdef";  ///< 与发布清单一致的小写字符表。
    std::string result;  ///< 十六进制文本。
    for (std::size_t i = 0; i < size; ++i) {
        result += alphabet[data[i] >> 4];
        result += alphabet[data[i] & 15];
    }
    return result;
}

/**
 * @brief 从锁定文件的起点读取并计算摘要，禁止使用缓存值。
 */
std::string fileDigest(HANDLE file) {
    Sha256 algorithm;  ///< 顺序读取，内存开销与文件大小无关。
    unsigned char buffer[65536];  ///< 固定大小的分块。
    DWORD count = 0;  ///< 本轮读取的字节数。
    if (!SetFilePointerEx(file, {}, nullptr, FILE_BEGIN))
        return {};
    while (ReadFile(file, buffer, sizeof(buffer), &count, nullptr)) {
        if (!count)
            return algorithm.finish();
        if (!algorithm.add(buffer, count))
            return {};
    }
    return {};
}

/**
 * @brief 检查最终路径的类型并拒绝设备及重解析点。
 */
bool plain(const fs::path& path, bool directory) {
    const DWORD attrs = GetFileAttributesW(path.c_str());  ///< 不跟随最终重解析点。
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) &&
           ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) == directory;
}

/**
 * @brief 逐层确认父目录为本地真实目录并限制路径形式。
 */
bool safeParents(const fs::path& path) {
    const auto& native = path.native();  ///< 禁止网络路径、设备路径、备用数据流和目录逃逸。
    if (!path.is_absolute() || native.size() < 4 || native[1] != ':' || native.find(L':', 2) != std::wstring::npos ||
        path.lexically_normal() != path || GetDriveTypeW(path.root_path().c_str()) != DRIVE_FIXED)
        return false;
    for (auto parent = path.parent_path(); parent != path.root_path(); parent = parent.parent_path()) {
        if (!plain(parent, true))
            return false;
    }
    return true;
}

namespace {
/**
 * @brief 校验单链接普通文件。仅事务快照允许助手在读取期间原子替换目录项。
 */
Handle openReadOnly(const fs::path& path, DWORD sharing) {
    if (!safeParents(path) || !plain(path, false))
        return Handle();
    Handle file(CreateFileW(
        path.c_str(), GENERIC_READ, sharing, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};  ///< 打开后再查文件属性，拒绝硬链接。
    if (!file || !GetFileInformationByHandle(file.get(), &info) || info.nNumberOfLinks != 1 ||
        info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        return Handle();
    return file;
}

}  // namespace

/**
 * @brief 安装验证及执行阶段禁止其他进程写入或重命名当前文件。
 */
Handle readLocked(const fs::path& path) {
    return openReadOnly(path, FILE_SHARE_READ);
}

/**
 * @brief 独立打开路径并复核摘要，拒绝不明文件。
 */
bool equalsDigest(const fs::path& path, const std::string& digest) {
    const auto file = readLocked(path);  ///< 使用一致的文件锁定规则。
    return digest.size() == 64 && file && fileDigest(file.get()) == digest;
}

/**
 * @brief 仅通过已验证摘要的同一文件句柄删除受控内容。
 */
bool removeOwned(const fs::path& path, const std::string& digest) {
    if (digest.size() != 64 || !safeParents(path) || !plain(path, false))
        return false;
    // 按同一句柄核验和删除，不能用另一个同名文件替换已核实的文件。
    Handle file(CreateFileW(
        path.c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};  ///< 坚持单链接普通文件。
    if (!file || !GetFileInformationByHandle(file.get(), &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || fileDigest(file.get()) != digest)
        return false;
    FILE_DISPOSITION_INFO disposition{TRUE};  ///< 关闭已核验的句柄后删除。
    return SetFileInformationByHandle(file.get(), FileDispositionInfo, &disposition, sizeof(disposition)) != FALSE;
}

/**
 * @brief 有界读取非空文本，拒绝内部空字节和截断。
 */
static bool readBounded(const Handle& file, std::string& result, DWORD limit) {
    LARGE_INTEGER size{};  ///< 文件实际大小。
    if (!file || !GetFileSizeEx(file.get(), &size) || size.QuadPart <= 0 || size.QuadPart > limit)
        return false;
    result.resize(static_cast<std::size_t>(size.QuadPart));
    DWORD count = 0;  ///< 完整内容长度。
    return ReadFile(file.get(), result.data(), static_cast<DWORD>(result.size()), &count, nullptr) &&
           count == result.size() && result.find('\0') == std::string::npos;
}

/**
 * @brief 读取配置和清单时保持文件锁定。
 */
bool readSmall(const fs::path& path, std::string& result, DWORD limit) {
    return readBounded(readLocked(path), result, limit);
}

/**
 * @brief 读取当前事务的单一快照，不能阻止健康确认后的最终状态落盘。
 */
bool readTransaction(const Location& where, std::string& result) {
    return readBounded(
        openReadOnly(where.records / L"transaction.txt", FILE_SHARE_READ | FILE_SHARE_DELETE), result, 4096);
}

/**
 * @brief 在同一目录独占创建临时文件，刷盘后替换事务记录。
 */
bool atomicWrite(const fs::path& path, const std::string& data) {
    const auto suffix = randomId();  ///< 同一目录内独占创建事务临时文件。
    if (suffix.empty() || !safeParents(path))
        return false;
    const auto temp = path.native() + L"." + suffix + L".partial";  ///< 仅本次调用有权移除此临时文件。
    Handle file(CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file)
        return false;
    DWORD count = 0;  ///< 实际落盘字节数。
    const bool ok = WriteFile(file.get(), data.data(), static_cast<DWORD>(data.size()), &count, nullptr) &&
                    count == data.size() && FlushFileBuffers(file.get());  ///< 先刷盘再替换。
    file.reset();
    if (ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH | MOVEFILE_REPLACE_EXISTING))
        return true;
    DeleteFileW(temp.c_str());
    return false;
}

/**
 * @brief 从内核查询进程真实映像，避免相信外部传入的启动路径。
 */
fs::path image(HANDLE process) {
    std::wstring path(32768, 0);  ///< 查询指定进程的实际映像路径。
    DWORD length = static_cast<DWORD>(path.size());  ///< Win32 实际路径长度。
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &length))
        return {};
    path.resize(length);
    return path;
}

/**
 * @brief 按安装位置计算实例键并确定当前用户的事务目录。
 */
Location locate(const fs::path& directory) {
    wchar_t root[MAX_PATH]{};  ///< 仅使用本用户的本地应用数据目录。
    const auto key = directoryKey(directory);  ///< 事务按不同安装位置隔离。
    if (key.empty() || SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, root) != S_OK)
        return {};
    return {directory, key, fs::path(root) / "EasyKiConverter" / "Updates" / key};
}

/**
 * @brief 逐级创建或检查当前用户私有记录目录。
 */
bool makeRecords(const Location& where) {
    if (where.key.empty())
        return false;
    auto base = where.records.parent_path().parent_path().parent_path();  ///< 已存在的本机用户目录。
    for (const auto& part : {std::wstring(L"EasyKiConverter"), std::wstring(L"Updates"), where.key}) {
        base /= part;
        if (!safeParents(base) ||
            (!CreateDirectoryW(base.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) || !plain(base, true))
            return false;
    }
    return true;
}

/**
 * @brief 按目录和角色隔离跨会话的运行标记。
 */
std::wstring mutexName(const Location& where, const std::wstring& kind) {
    return L"Global\\EasyKiConverter." + kind + L"." + where.key;
}

/**
 * @brief 只要锁存在或无法安全查询，就按已被占用处理。
 */
bool occupied(const std::wstring& name) {
    Handle existing(OpenMutexW(SYNCHRONIZE, FALSE, name.c_str()));  ///< 其他会话拒绝访问也视为占用。
    return existing || GetLastError() != ERROR_FILE_NOT_FOUND;
}

/**
 * @brief 原子创建单个互斥标记，已有同名对象时拒绝接管。
 */
Handle exclusive(const std::wstring& name) {
    SetLastError(ERROR_SUCCESS);
    Handle guard(CreateMutexW(nullptr, FALSE, name.c_str()));  ///< 内核原子创建，随进程退出自动释放。
    if (!guard || GetLastError() == ERROR_ALREADY_EXISTS)
        return Handle();
    return guard;
}

/**
 * @brief 同时检查已登记的实例和同目录的历史版本进程。
 */
bool otherInstances(const Location& where, DWORD origin) {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));  ///< 进程快照用于识别同目录实例。
    PROCESSENTRY32W entry{};  ///< 当前进程记录。
    entry.dwSize = sizeof(entry);
    if (!snapshot || !Process32FirstW(snapshot.get(), &entry))
        return true;
    do {
        if (entry.th32ProcessID == origin)
            continue;
        // 当前进程派生的日志子进程在统一退出阶段被回收，最终仍须检查全目录运行锁。
        if (entry.th32ParentProcessID == origin &&
            occupied(mutexName(where, L"Logger." + std::to_wstring(entry.th32ProcessID))))
            continue;
        if (occupied(mutexName(where, L"Instance." + std::to_wstring(entry.th32ProcessID))))
            return true;
        if (_wcsicmp(entry.szExeFile, L"easykiconverter.exe") && _wcsicmp(entry.szExeFile, L"easyki-log-worker.exe"))
            continue;
        Handle process(
            OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID));  ///< 兼容未登记的旧版进程。
        if (process && !_wcsicmp(image(process.get()).parent_path().c_str(), where.directory.c_str()))
            return true;
    } while (Process32NextW(snapshot.get(), &entry));
    return GetLastError() != ERROR_NO_MORE_FILES;
}

/**
 * @brief 拒绝非规范 UUID，避免不同目录表示同一笔事务。
 */
bool validTransactionId(const std::string& id) {
    if (id.size() != 36 || id[14] != '4' || std::string_view("89ab").find(id[19]) == std::string_view::npos)
        return false;
    for (std::size_t i = 0; i < id.size(); ++i) {
        const bool separator = i == 8 || i == 13 || i == 18 || i == 23;  ///< 固定的分组位置。
        if (separator ? id[i] != '-' : std::string_view("0123456789abcdef").find(id[i]) == std::string_view::npos)
            return false;
    }
    return true;
}

/**
 * @brief 仅为旧版完整事务生成去重键，不能解释为新版本的备份目录。
 */
std::string legacyTransactionId(std::string record) {
    Sha256 hash;  ///< 复用本机摘要实现，记录已由调用者限长。
    if (record.empty() || record.size() > 4096 || !hash.add(record.data(), static_cast<ULONG>(record.size())))
        return {};
    const auto digest = hash.finish();  ///< 摘要生成失败时不产生可混淆的常量键。
    return digest.empty() ? "" : "legacy-" + digest;
}

/**
 * @brief 按需持久化事务，并追加固定诊断字段。
 * @param persist 只有已接管事务的助手才能更新状态文件。
 */
static bool writeStage(const Location& where,
                       const Request& request,
                       const std::string& state,
                       const std::string& reason,
                       bool persist) {
    if (!validTransactionId(request.transactionId))
        return false;
    FILETIME time{};  ///< Windows 文件时间，不含本机隐私信息。
    GetSystemTimeAsFileTime(&time);
    const auto ticks =
        (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;  ///< 100 纳秒计时。
    const std::string data = state + "\n2\n" + request.transactionId + "\n" + request.current + "\n" + request.target +
                             "\n" + request.distribution + "\n" + request.channel + "\n" + request.digest + "\n" +
                             std::to_string(ticks) + "\n" + reason + "\n";  ///< 不写授权地址、口令和签名材料。
    if (!makeRecords(where) || (persist && !atomicWrite(where.records / L"transaction.txt", data)))
        return false;
    const auto path = where.records / L"update.log";  ///< 仅记录固定阶段和诊断代码。
    if (!safeParents(path))
        return false;
    Handle log(CreateFileW(path.c_str(),
                           FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ,
                           nullptr,
                           OPEN_ALWAYS,
                           FILE_FLAG_OPEN_REPARSE_POINT,
                           nullptr));  ///< 拒绝重解析指向外部文件。
    BY_HANDLE_FILE_INFORMATION info{};  ///< 禁止写入硬链接。
    if (!log || !GetFileInformationByHandle(log.get(), &info) || info.nNumberOfLinks != 1 ||
        info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
        return false;
    const auto line = std::to_string(ticks) + " " + request.transactionId + " " + request.current + " -> " +
                      request.target + " " + state + " " + reason + "\r\n";  ///< 追加写入可审计记录。
    DWORD count = 0;  ///< 记录写入长度。
    return WriteFile(log.get(), line.data(), static_cast<DWORD>(line.size()), &count, nullptr) &&
           count == line.size() && FlushFileBuffers(log.get());
}

/**
 * @brief 写入本次安装的事务记录与诊断日志。
 */
bool saveStage(const Location& where, const Request& request, const std::string& state, const std::string& reason) {
    return writeStage(where, request, state, reason, true);
}

/**
 * @brief 新请求尚未接管目录，只追加失败原因，保留上一笔健康确认供解锁后重试。
 */
bool logSwapFailure(const Location& where, const Request& request) {
    return writeStage(where, request, "recoveryRequired", "previous-swap location=portable.swap", false);
}

/**
 * @brief 识别由系统包管理器维护的安装，禁止原位覆盖。
 */
bool isPackaged() {
    using Query = LONG(WINAPI*)(UINT32*, PWSTR);
    const auto query = reinterpret_cast<Query>(GetProcAddress(
        GetModuleHandleW(L"kernel32.dll"), "GetCurrentPackageFullName"));  ///< 系统维护的软件包不能自行覆盖。
    UINT32 size = 0;  ///< 仅查询所需长度。
    return query && query(&size, nullptr) != APPMODEL_ERROR_NO_PACKAGE;
}

namespace {
using VersionKey = std::array<unsigned, 6>;

/**
 * @brief 严格解析已签名制品及本机版本，避免字典序、高位溢出和跨通道误判。
 */
bool versionKey(const std::string& raw, const std::string& channel, VersionKey& result) {
    std::string_view rest(raw);  ///< 按可选补丁、通道、日期和构建号依次消费。
    const auto take = [&](std::string_view text) {  ///< 只移动已匹配前缀。
        if (rest.substr(0, text.size()) != text)
            return false;
        rest.remove_prefix(text.size());
        return true;
    };
    const auto number = [&](unsigned& value) {  ///< 只读取无前导零的非负整数。
        if (rest.empty())
            return false;
        const auto field = std::from_chars(rest.data(), rest.data() + rest.size(), value);  ///< 不允许整数溢出。
        if (field.ec != std::errc() || (field.ptr - rest.data() > 1 && rest.front() == '0'))
            return false;
        rest.remove_prefix(field.ptr - rest.data());
        return true;
    };
    if (!number(result[0]) || !take(".") || !number(result[1]))
        return false;
    const bool patch = take(".");  ///< 正式版本可能省略零补丁号。
    if ((patch && !number(result[2])) || result[0] > 65535 || result[1] > 65535 || result[2] > 65535)
        return false;
    if (channel == "stable")
        return rest.empty();
    if (channel == "beta") {
        if (patch && take("-beta."))
            result[3] = 1;
        else if (take(patch ? "-rc." : "-rc"))
            result[3] = 2;
        else
            return false;
        return number(result[5]) && result[5] && rest.empty();
    }
    if (channel != "nightly" || !take("-dev.") || rest.find('.') != 8 || !number(result[4]) || !take(".") ||
        !number(result[5]) || !result[5] || !take("+git."))
        return false;
    return rest.size() == 12 && rest.find_first_not_of("abcdef0123456789") == std::string_view::npos;
}
}  // namespace

/**
 * @brief 自动升级只接受同通道更高版本，显式选择单独处理。
 */
bool versionPolicy(const Request& request) {
    if (request.explicitChoice)
        return true;
    VersionKey before{}, after{};  ///< 同一流水号换提交不能自动覆盖。
    return request.minimumSequence > 0 && versionKey(request.current, request.channel, before) &&
           versionKey(request.target, request.channel, after) && before < after;
}

/**
 * @brief 复核分发类型、编译架构、降级权限和清单签名。
 */
bool validateRequest(const Request& request) {
    const fs::path package(request.package);  ///< 不允许由发布清单下发可执行命令。
    if (!validTransactionId(request.transactionId) || isPackaged() || elevated() || !versionPolicy(request) ||
        (request.distribution != "portable" && request.distribution != "installer") || !safeParents(package) ||
        request.current.empty() || request.current.find_first_of("\r\n") != std::string::npos)
        return false;
#if defined(_M_ARM64) || defined(__aarch64__)
    if (request.architecture != "arm64")
        return false;
#else
    if (request.architecture != "x86_64")
        return false;
#endif
    return UpdateTrust::verify(request.manifest,
                               request.signature,
                               request.channel,
                               request.target,
                               "windows",
                               request.architecture,
                               request.distribution,
                               utf8(package.filename().native()),
                               request.size,
                               request.digest,
                               request.minimumSequence);
}

/**
 * @brief 以普通用户身份启动固定主程序，等待健康回执或提前退出。
 */
bool startAndWait(const Location& where, bool& exited, DWORD timeout) {
    exited = false;
    const auto app = where.directory / "easykiconverter.exe";  ///< 始终重新启动固定位置的主程序。
    STARTUPINFOW startup{};  ///< 子进程在健康事件创建前保持挂起。
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};  ///< 仅跟踪助手亲自创建的进程。
    if (!CreateProcessW(app.c_str(),
                        nullptr,
                        nullptr,
                        nullptr,
                        FALSE,
                        CREATE_SUSPENDED,
                        nullptr,
                        where.directory.c_str(),
                        &startup,
                        &child)) {
        exited = true;
        return false;
    }
    Handle process(child.hProcess);  ///< 监听进程是否提前退出。
    Handle thread(child.hThread);  ///< 启动主线程。
    const auto name = L"Local\\EasyKiConverter.Healthy." + where.key + L"." +
                      std::to_wstring(child.dwProcessId);  ///< 每次启动独立命名。
    SetLastError(ERROR_SUCCESS);
    Handle event(CreateEventW(nullptr, TRUE, FALSE, name.c_str()));  ///< 健康事件不能复用已有对象。
    const bool fresh = event && GetLastError() != ERROR_ALREADY_EXISTS;  ///< 拒绝预先创建的对象。
    if (ResumeThread(thread.get()) == static_cast<DWORD>(-1) || !fresh)
        return false;
    const HANDLE handles[]{process.get(), event.get()};  ///< 优先处理过早退出。
    const auto result = WaitForMultipleObjects(2, handles, FALSE, timeout);  ///< 不终止用户进程。
    exited = result == WAIT_OBJECT_0;
    return result == WAIT_OBJECT_0 + 1 && WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT;
}
}  // namespace EasyKiConverter::Install::Native

namespace EasyKiConverter::Install {
/**
 * @brief 要求 Windows 信任链及代码签名叶子证书指纹均通过。
 */
bool verifyPublisher(const std::wstring& package) {
    const auto lock = Native::readLocked(package);  ///< 校验前锁定普通文件。
    if (!lock)
        return false;
    WINTRUST_FILE_INFO file{};  ///< 显式指定文件和锁定句柄。
    file.cbStruct = sizeof(file);
    file.pcwszFilePath = package.c_str();
    file.hFile = lock.get();
    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;  ///< Windows Authenticode 通用验证策略。
    WINTRUST_DATA trust{};  ///< 不允许弹窗或交互忽略证书错误。
    trust.cbStruct = sizeof(trust);
    trust.dwUIChoice = WTD_UI_NONE;
    trust.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    trust.dwUnionChoice = WTD_CHOICE_FILE;
    trust.pFile = &file;
    trust.dwStateAction = WTD_STATEACTION_VERIFY;
    constexpr DWORD rejectLegacyDigest = 0x00002000;  ///< WTD_DISABLE_MD2_MD4，兼容较旧的 MinGW 头文件。
    trust.dwProvFlags = WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT | rejectLegacyDigest;
    const LONG result = WinVerifyTrust(nullptr, &policy, &trust);  ///< 仅接受系统成功返回值。
    bool valid = false;  ///< 还必须核对确实通过信任验证的签名者。
    if (result == ERROR_SUCCESS) {
        auto* provider = WTHelperProvDataFromStateData(trust.hWVTStateData);  ///< 实际受信任提供程序。
        auto* signer =
            provider ? WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0) : nullptr;  ///< 不使用时间戳签名者。
        if (signer && signer->csCertChain && signer->pasCertChain && signer->pasCertChain->pCert) {
            unsigned char hash[32]{};  ///< 叶子证书编码的 SHA-256 指纹。
            DWORD size = sizeof(hash);  ///< 确认完整摘要长度。
            valid =
                CertGetCertificateContextProperty(signer->pasCertChain->pCert, CERT_SHA256_HASH_PROP_ID, hash, &size) &&
                size == sizeof(hash) && UpdateTrust::trustedPublisher(Native::hex(hash, size));
        }
    }
    trust.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policy, &trust);
    return valid;
}
}  // namespace EasyKiConverter::Install
