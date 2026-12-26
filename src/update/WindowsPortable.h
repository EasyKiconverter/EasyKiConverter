/**
 * @file WindowsPortable.h
 * @brief 便携版有界解压、按清单保护用户文件和原子目录切换。
 */
#pragma once

#include "WindowsNative.h"

#include <functional>
#include <map>

namespace EasyKiConverter::Install::Native {

/**
 * @brief 严格的 Windows 路径排序，禁止大小写别名覆盖。
 */
struct IgnoreCase {
    /**
     * @brief 按 Windows 序数规则识别忽略大小写后的同一路径。
     * @param first 第一个相对路径。
     * @param second 第二个相对路径。
     */
    bool operator()(const std::wstring& first, const std::wstring& second) const {
        return CompareStringOrdinal(first.c_str(), -1, second.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};

using Inventory = std::map<std::wstring, std::string, IgnoreCase>;

/**
 * @brief 拒绝绝对路径、设备名、流、多层逃逸和模糊路径。
 * @param name ZIP 清单相对路径。
 */
bool safeRelative(const std::wstring& name);

/**
 * @brief 将已校验的归档解压到不存在的独占目录。
 * @param package 原始锁定句柄。
 * @param path 新建的暂存目录。
 * @param files 通过摘要校验的文件清单。
 */
bool unpack(HANDLE package, const fs::path& path, Inventory& files);

/**
 * @brief 从明文交付清单校验每一项并生成可安全清理的文件集合。
 * @param path 对应安装目录。
 * @param files 通过摘要校验的文件清单。
 */
bool loadInventory(const fs::path& path, Inventory& files);

/**
 * @brief 只删除给定清单中摘要完全一致的文件，不递归删除。
 * @param path 已切换出的目录。
 * @param files 交付时的原始文件清单。
 */
void cleanupInventory(const fs::path& path, const Inventory& files);

/**
 * @brief 助手独占事务和目录更新权，复查其他实例后才可执行恢复。
 */
struct UpdateLocks {
    Handle transaction;  ///< 健康确认期间继续保持事务独占。
    Handle gate;  ///< 仅在重启前释放，清理和回滚前重新取得。
    UpdateLocks(const Location& where, DWORD parent);

    explicit operator bool() const {
        return transaction && gate;
    }
};

/**
 * @brief 仅处理上一笔便携事务有记录的目录，安装器不读取便携记录。
 * @param where 受控安装位置与事务目录。
 * @param distribution 已签名请求中的分发类型。
 * @param locks 当前助手持有的两道独占标记。
 * @param verify 校验预期安装版本、分发身份及发布者。
 */
bool recoverPortableSwap(const Location& where,
                         const std::string& distribution,
                         const UpdateLocks& locks,
                         const std::function<bool(const fs::path&)>& verify);

/**
 * @brief 便携安装状态。只能在同一文件系统内改名切换。
 */
class Portable {
public:
    Portable(const Location& where, const std::string& id, const UpdateLocks& locks);
    Portable(const Portable&) = delete;
    Portable& operator=(const Portable&) = delete;

    /** @brief 由事务标识唯一确定的旧版位置。 */
    const fs::path& backup() const {
        return m_backup;
    }

    ~Portable();
    /**
     * @brief 校验并展开归档，原程序仍在运行。
     */
    bool prepare(HANDLE archive);
    /**
     * @brief 原应用完全退出后保留用户文件，执行两次受控改名。
     */
    bool activate();
    /**
     * @brief 仅在新进程已退出且文件完整时恢复原目录。
     */
    bool rollback();
    /**
     * @brief 健康检查通过后清理旧版仍一致的受管文件。
     */
    void complete();

    /**
     * @brief 当前暂存路径。
     */
    const fs::path& stage() const {
        return m_stage;
    }

    /**
     * @brief 原目录仍存在且未被替换。
     */
    bool originalPresent() const {
        Inventory current;  ///< 不能仅凭改名尚未发生就认定原目录仍然完整。
        return !m_moved && !m_before.empty() && loadInventory(m_root, current) && current == m_before;
    }

private:
    const UpdateLocks& m_locks;  ///< 非持锁阶段不改动暂存或备份。
    std::string m_id;  ///< 经过校验的事务标识。
    fs::path m_record;  ///< 不从日志读取任意文件路径。
    fs::path m_root;  ///< 主程序所在目录。
    fs::path m_stage;  ///< 同级暂存路径。
    fs::path m_backup;  ///< 原程序备份。
    Inventory m_before;  ///< 原始安装文件。
    Inventory m_after;  ///< 新版安装文件。
    bool m_moved{};  ///< 原始目录是否已改名。
    bool m_active{};  ///< 新版本是否已切换成功。
};
}  // namespace EasyKiConverter::Install::Native
