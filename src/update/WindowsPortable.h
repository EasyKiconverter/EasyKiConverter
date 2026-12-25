/**
 * @file WindowsPortable.h
 * @brief 便携版有界解压、按清单保护用户文件和原子目录切换。
 */
#pragma once

#include "WindowsNative.h"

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
 * @brief 进程中断后恢复便携切换残留：主目录缺失时还原自校验通过的旧版备份。
 * @param root 便携主程序所在目录。
 * @return 主目录最终可用时返回真；无法确认归属的残留一律保留。
 */
bool recoverPortableSwap(const fs::path& root);

/**
 * @brief 便携安装状态。只能在同一文件系统内改名切换。
 */
class Portable {
public:
    explicit Portable(const fs::path& directory);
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
        return !m_moved;
    }

private:
    fs::path m_root;  ///< 主程序所在目录。
    fs::path m_stage;  ///< 同级暂存路径。
    fs::path m_backup;  ///< 原程序备份。
    Inventory m_before;  ///< 原始安装文件。
    Inventory m_after;  ///< 新版安装文件。
    bool m_moved{};  ///< 原始目录是否已改名。
    bool m_active{};  ///< 新版本是否已切换成功。
};
}  // namespace EasyKiConverter::Install::Native
