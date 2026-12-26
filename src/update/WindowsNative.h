/**
 * @file WindowsNative.h
 * @brief 安装桥和助手共享的句柄、文件、事务及进程协议。
 */
#pragma once

#include "WindowsInstallVerification.h"
#include "WindowsUpdateBridge.h"

#include <filesystem>
#include <utility>

namespace EasyKiConverter::Install::Native {
namespace fs = std::filesystem;

/**
 * @brief 独占所有权的 Win32 内核句柄。
 */
class Handle {
public:
    /**
     * @brief 统一将 Win32 的空句柄和无效文件句柄视为未持有资源。
     * @param value 调用方转交的原始句柄。
     */
    explicit Handle(HANDLE value = nullptr) : m_value(value == INVALID_HANDLE_VALUE ? nullptr : value) {}

    ~Handle() {
        reset();
    }

    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    Handle(Handle&& other) noexcept : m_value(std::exchange(other.m_value, nullptr)) {}

    Handle& operator=(Handle&& other) noexcept {
        reset(std::exchange(other.m_value, nullptr));
        return *this;
    }

    explicit operator bool() const {
        return m_value != nullptr;
    }

    /**
     * @brief 借用句柄，不转移所有权。
     */
    HANDLE get() const {
        return m_value;
    }

    /**
     * @brief 关闭旧句柄并接管指定的新句柄。
     */
    void reset(HANDLE value = nullptr) {
        if (m_value)
            CloseHandle(m_value);
        m_value = value;
    }

private:
    HANDLE m_value{};  ///< 唯一拥有的系统句柄。
};

/**
 * @brief 在专用继承映射中传递的就绪结果。
 */
enum class Status : DWORD { Pending, Ready, Busy, Invalid, Trust, Storage, Launch, Cancelled };

/**
 * @brief 仅在父子进程间共享，含固定上限，无路径和清单命令行参数。
 */
struct Envelope {
    DWORD schema;  ///< 映射格式版本。
    Status status;  ///< 助手就绪结果。
    char transactionId[37];  ///< 小写 UUID 及结尾空字符。
    wchar_t package[1024];  ///< 仅允许本地绝对路径。
    char current[128];  ///< 原版本。
    char target[128];  ///< 目标版本。
    char channel[16];  ///< 更新通道。
    char distribution[16];  ///< 分发类型。
    char architecture[16];  ///< 目标架构。
    char digest[65];  ///< 预期摘要。
    char manifest[65537];  ///< 已签名原文。
    char signature[128];  ///< 独立签名。
    std::uint64_t size;  ///< 文件长度。
    std::uint64_t minimumSequence;  ///< 自动更新的最低发布序列。
    DWORD explicitChoice;  ///< 明确允许手动切换。
};

/**
 * @brief 父进程映射读写视图。
 */
class View {
public:
    /**
     * @brief 将继承的共享映射限制到协议结构的固定长度。
     * @param section 父进程创建的文件映射句柄。
     */
    explicit View(HANDLE section)
        : data(static_cast<Envelope*>(MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, sizeof(Envelope)))) {}

    ~View() {
        if (data)
            UnmapViewOfFile(data);
    }

    View(const View&) = delete;
    View& operator=(const View&) = delete;
    Envelope* const data;  ///< 映射失败时为空。
};

constexpr DWORD protocol = 2;  ///< 本机协议版本。
constexpr DWORD readyTimeout = 120000;  ///< 允许离线验证和压缩包处理的最大时长。
constexpr DWORD exitTimeout = 120000;  ///< 业务关闭的最大等待时长。

/**
 * @brief 已核实的安装目录、实例键和本用户的记录目录。
 */
struct Location {
    fs::path directory;  ///< 主程序所在目录。
    std::wstring key;  ///< 目录的规范化摘要。
    fs::path records;  ///< 独立于安装目录的事务目录。
};

/**
 * @brief 新建一次性交接标识，禁止使用固定命令行开关绕过安装锁。
 */
std::wstring randomId();
/**
 * @brief 仅允许用户确认的降级，自动操作必须同通道严格前进。
 */
bool versionPolicy(const Request& request);

/**
 * @brief 将 Windows 字符串严格转换为协议中的 UTF-8。
 */
std::string utf8(const std::wstring& input);
/**
 * @brief 将 UTF-8 名称严格转换为 Windows 路径，拒绝无效字节。
 */
std::wstring wide(const std::string& input);
/**
 * @brief 按从高到低的半字节顺序编码原始摘要。
 */
std::string hex(const unsigned char* data, std::size_t size);
/**
 * @brief 从锁定文件的起点读取并计算摘要，禁止使用缓存值。
 */
std::string fileDigest(HANDLE file);
/**
 * @brief 检查最终路径的类型并拒绝设备及重解析点。
 */
bool plain(const fs::path& path, bool directory);
/**
 * @brief 逐层确认父目录为本地真实目录并限制路径形式。
 */
bool safeParents(const fs::path& path);
/**
 * @brief 只读锁定单链接普通文件，拒绝写入和删除共享。
 */
Handle readLocked(const fs::path& path);
/**
 * @brief 独立打开路径并复核摘要，拒绝不明文件。
 */
bool equalsDigest(const fs::path& path, const std::string& digest);
/**
 * @brief 仅通过已验证摘要的同一文件句柄删除受控内容。
 */
bool removeOwned(const fs::path& path, const std::string& digest);
/**
 * @brief 有界读取非空文本，拒绝内部空字节和截断。
 */
bool readSmall(const fs::path& path, std::string& result, DWORD limit);
/**
 * @brief 读取当前事务的单一快照，允许助手原子替换该记录。
 */
bool readTransaction(const Location& where, std::string& result);
/**
 * @brief 在同一目录独占创建临时文件，刷盘后替换事务记录。
 */
bool atomicWrite(const fs::path& path, const std::string& data);
/**
 * @brief 从内核查询进程真实映像，避免相信外部传入的启动路径。
 */
fs::path image(HANDLE process);
/**
 * @brief 按安装位置计算实例键并确定当前用户的事务目录。
 */
Location locate(const fs::path& directory);
/**
 * @brief 逐级创建或检查当前用户私有记录目录。
 */
bool makeRecords(const Location& where);
/**
 * @brief 按目录和角色隔离跨会话的运行标记。
 */
std::wstring mutexName(const Location& where, const std::wstring& kind);
/**
 * @brief 只要锁存在或无法安全查询，就按已被占用处理。
 */
bool occupied(const std::wstring& name);
/**
 * @brief 原子创建单个互斥标记，已有同名对象时拒绝接管。
 */
Handle exclusive(const std::wstring& name);
/**
 * @brief 同时检查已登记的实例和同目录的历史版本进程。
 */
bool otherInstances(const Location& where, DWORD origin);
/**
 * @brief 严格限定由客户端生成的无花括号第四版 UUID。
 */
bool validTransactionId(const std::string& id);
/**
 * @brief 为缺少事务标识的旧版记录生成稳定的通知去重键。
 */
std::string legacyTransactionId(std::string record);
/**
 * @brief 仅记录历史恢复失败，禁止覆盖待复核的事务状态。
 */
bool logSwapFailure(const Location& where, const Request& request);

/**
 * @brief 先原子更新当前事务，再将固定诊断字段追加到日志。
 */
bool saveStage(const Location& where, const Request& request, const std::string& state, const std::string& reason = {});
/**
 * @brief 复核分发类型、编译架构、降级权限和清单签名。
 */
bool validateRequest(const Request& request);
/**
 * @brief 以普通用户身份启动固定主程序，等待健康回执或提前退出。
 */
bool startAndWait(const Location& where, bool& exited, DWORD timeout = 60000);
/**
 * @brief 识别由系统包管理器维护的安装，禁止原位覆盖。
 */
bool isPackaged();
/**
 * @brief 严格解析事务并区分尚在执行和异常中断的阶段。
 */
std::string transactionState(const Location& where, std::string* transactionId = nullptr);
Handle launchPrivate(const fs::path& worker, HANDLE (&objects)[6]);
/**
 * @brief 区分取消、超时、助手退出和可信就绪响应。
 */
std::string awaitReady(const Envelope& data, HANDLE cancel, HANDLE ready, HANDLE child, DWORD timeout);
}  // namespace EasyKiConverter::Install::Native
