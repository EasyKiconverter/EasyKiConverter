/**
 * @file WindowsPortable.cpp
 * @brief 严格验证便携包库存，在主进程退出后进行可恢复的相邻目录切换。
 */
#include "WindowsPortable.h"

#include <algorithm>
#include <cstring>
#include <miniz.h>
#include <set>
#include <sstream>

namespace EasyKiConverter::Install::Native {
namespace {
constexpr auto inventoryName = L"EasyKiConverter.files";  ///< 交付时生成的文件摘要清单。
constexpr std::uint64_t maxBytes = 4ULL << 30;  ///< 解压后所有文件累计上限。
constexpr unsigned maxFiles = 30000;  ///< 避免海量空目录和过度内存分配。

/**
 * @brief 逐层建立普通目录，绝不经由链接写入外部位置。
 */
bool createParents(const fs::path& root, const fs::path& relative) {
    fs::path current = root;  ///< 始终从受控根目录逐级创建，拒绝重解析点。
    if (!plain(root, true))
        return false;
    for (const auto& part : relative) {
        current /= part;
        if ((!CreateDirectoryW(current.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) ||
            !plain(current, true))
            return false;
    }
    return true;
}

/**
 * @brief 从锁定的归档句柄读取指定范围的压缩数据。
 */
size_t readZip(void* opaque, mz_uint64 offset, void* destination, size_t count) {
    LARGE_INTEGER at{};  ///< 使用归档的锁定句柄，禁止按路径重开。
    at.QuadPart = static_cast<LONGLONG>(offset);
    DWORD received = 0;  ///< 本轮读取的实际长度。
    if (count > MAXDWORD || !SetFilePointerEx(opaque, at, nullptr, FILE_BEGIN) ||
        !ReadFile(opaque, destination, static_cast<DWORD>(count), &received, nullptr))
        return 0;
    return received;
}

struct Output {
    HANDLE file;  ///< 独占目标文件。
    std::uint64_t expected;  ///< 归档声明的文件长度。
    std::uint64_t written{};  ///< 禁止越界或非连续写入。
};

/**
 * @brief 拒绝越界和非连续输出，限制归档成员展开长度。
 */
size_t writePart(void* opaque, mz_uint64 offset, const void* source, size_t count) {
    auto& output = *static_cast<Output*>(opaque);  ///< 当前受控输出。
    DWORD written = 0;  ///< 写入字节数。
    if (offset != output.written || count > output.expected - output.written || count > MAXDWORD ||
        !WriteFile(output.file, source, static_cast<DWORD>(count), &written, nullptr))
        return 0;
    output.written += written;
    return written;
}

/**
 * @brief 约束展开大小、条目类型、名称唯一性并记录实际创建的文件。
 */
bool extract(mz_zip_archive& archive, const fs::path& path, Inventory& created) {
    const auto count = mz_zip_reader_get_num_files(&archive);  ///< 中央目录记录数。
    if (!count || count > maxFiles)
        return false;
    std::set<std::wstring, IgnoreCase> entries;  ///< 规范化后的路径全局唯一。
    std::uint64_t total = 0;  ///< 累计展开大小。
    for (mz_uint index = 0; index < count; ++index) {
        mz_zip_archive_file_stat item{};  ///< 当前文件的属性、名称和长度。
        if (!mz_zip_reader_file_stat(&archive, index, &item) || item.m_is_encrypted || !item.m_is_supported ||
            (item.m_external_attr & FILE_ATTRIBUTE_REPARSE_POINT) ||
            mz_zip_reader_get_filename(&archive, index, nullptr, 0) != std::strlen(item.m_filename) + 1 ||
            item.m_uncomp_size > (1ULL << 30) || item.m_uncomp_size > maxBytes - total)
            return false;
        total += item.m_uncomp_size;
        const auto mode = (item.m_external_attr >> 16) & 0170000;  ///< 拒绝 Unix 符号链接、管道和设备。
        if (mode && mode != 0100000 && mode != 0040000)
            return false;
        auto name = wide(item.m_filename);  ///< Windows 压缩工具可能使用反斜杠。
        std::replace(name.begin(), name.end(), L'\\', L'/');
        if (!name.empty() && name.back() == L'/' && item.m_is_directory)
            name.pop_back();
        if (!safeRelative(name) || !entries.insert(name).second)
            return false;
        const fs::path relative(name);  ///< 仅使用已检查、无歧义的相对路径。
        if (item.m_is_directory) {
            if (item.m_uncomp_size || !createParents(path, relative))
                return false;
            continue;
        }
        const auto target = path / relative;  ///< 当前交付文件。
        if (!createParents(path, relative.parent_path()) || !safeParents(target))
            return false;
        // 独占创建，用户额外放入的任何文件都不会被覆盖。
        Handle file(CreateFileW(
            target.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file)
            return false;
        Output output{file.get(), item.m_uncomp_size};  ///< 回调对每个文件单独限制展开长度。
        const bool ok = mz_zip_reader_extract_to_callback(&archive, index, writePart, &output, 0) &&
                        output.written == output.expected && FlushFileBuffers(file.get());  ///< 校验 CRC 和文件大小。
        created[name] = fileDigest(file.get());
        if (!ok || created[name].empty())
            return false;
    }
    return true;
}

/**
 * @brief 将不属于交付清单的用户数据核验后复制到新目录。
 */
bool preserveExtras(const fs::path& source, const fs::path& target, const Inventory& before, const Inventory& after) {
    std::error_code error;  ///< 任何不可访问目录都阻止替换。
    fs::recursive_directory_iterator files(source, error);  ///< 默认不跟随符号链接。
    for (fs::recursive_directory_iterator end; !error && files != end; files.increment(error)) {
        const auto& path = files->path();  ///< 仍在原位置的候选用户文件。
        const auto rel = path.lexically_relative(source);  ///< 不调用可能跟随链接的相对路径解析。
        const auto name = rel.generic_wstring();  ///< 与交付清单统一的分隔符。
        if (!safeRelative(name) || !safeParents(path))
            return false;
        if (plain(path, true)) {
            if (!createParents(target, rel))
                return false;
            continue;
        }
        if (!plain(path, false))
            return false;
        if (before.count(name))
            continue;
        if (after.count(name))
            return false;
        // 避免把旧版插件、可加载代码或 Qt 搜索路径注入新版运行环境。
        const auto extension = rel.extension().native();  ///< 不能自动迁移的可执行类型。
        for (const auto* blocked : {L".exe", L".dll", L".qml", L".js", L".bat", L".cmd", L".ps1"}) {
            if (!_wcsicmp(extension.c_str(), blocked))
                return false;
        }
        if (!_wcsicmp(rel.filename().c_str(), L"qt.conf"))
            return false;
        const auto original = readLocked(path);  ///< 复制过程中避免写入或删除。
        const auto output = target / rel;  ///< 新目录中的同名用户文件。
        if (!original || !safeParents(output) || !CopyFileW(path.c_str(), output.c_str(), TRUE) ||
            !equalsDigest(output, fileDigest(original.get())))
            return false;
    }
    return !error;
}

/**
 * @brief 验证暂存目录不包含清单之外的文件或重解析点。
 */
bool exactStage(const fs::path& root, const Inventory& files) {
    std::error_code error;  ///< 拒绝解压完成后新增的可执行文件或重解析目录。
    fs::recursive_directory_iterator it(root, error);  ///< 不跟随任何链接。
    for (fs::recursive_directory_iterator end; !error && it != end; it.increment(error)) {
        const auto& entry = it->path();  ///< 进入用户文件迁移前先验证暂存目录。
        if (!plain(entry, true) &&
            (!plain(entry, false) || !files.count(entry.lexically_relative(root).generic_wstring())))
            return false;
    }
    return !error;
}

/**
 * @brief 仅使用相邻目录间不覆盖目标的原子改名。
 */
bool change(const fs::path& from, const fs::path& to) {
    return safeParents(from) && safeParents(to) && plain(from, true) &&
           MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH);
}
}  // namespace

/**
 * @brief 检查 Windows 相对路径的每个组件，拒绝保留名和路径逃逸。
 */
bool safeRelative(const std::wstring& name) {
    if (name.empty() || name.size() > 480 || name.front() == L'/' || name.back() == L'/' ||
        name.find_first_of(L"\\:*?\"<>|") != std::wstring::npos ||
        std::any_of(name.begin(), name.end(), [](wchar_t c) { return c < 32; }))
        return false;
    std::wistringstream stream(name);  ///< 逐个验证组件，包括嵌套的保留设备名。
    std::wstring item;  ///< 当前路径片段。
    while (std::getline(stream, item, L'/')) {
        if (item.empty() || item.size() > 255 || item.back() == L'.' || item.back() == L' ')
            return false;
        auto stem = item.substr(0, item.find(L'.'));  ///< 保留名带扩展名时仍可能被识别为设备。
        while (!stem.empty() && stem.back() == L' ')
            stem.pop_back();
        CharUpperBuffW(stem.data(), static_cast<DWORD>(stem.size()));
        if (stem == L"CON" || stem == L"NUL" || stem == L"AUX" || stem == L"PRN" || stem == L"CONIN$" ||
            stem == L"CONOUT$" ||
            (stem.size() == 4 && (stem.substr(0, 3) == L"COM" || stem.substr(0, 3) == L"LPT") &&
             std::wstring(L"0123456789¹²³").find(stem.back()) != std::wstring::npos))
            return false;
    }
    return true;
}

/**
 * @brief 核验受管文件清单的格式、必需条目和实际内容。
 */
bool loadInventory(const fs::path& path, Inventory& files) {
    const auto list = path / inventoryName;  ///< 由打包工具生成，禁止把目录遍历结果当作所有权证明。
    std::string raw;  ///< 限制清单长度。
    if (!readSmall(list, raw, 8 << 20))
        return false;
    Inventory actual;  ///< 成功后再替换原始数据。
    std::istringstream stream(raw);  ///< 每行由摘要和标准相对路径组成。
    std::string line;  ///< 当前记录的 UTF-8 原文。
    while (std::getline(stream, line)) {
        if (actual.size() >= maxFiles || line.size() < 67 || line.substr(64, 2) != "  " ||
            line.find_first_not_of("0123456789abcdef") < 64)
            return false;
        const auto relative = wide(line.substr(66));  ///< 绝不允许跳出程序目录。
        const auto hash = line.substr(0, 64);  ///< 本地文件必须仍为交付内容。
        if (!safeRelative(relative) || !actual.emplace(relative, hash).second || !equalsDigest(path / relative, hash))
            return false;
    }
    const auto handle = readLocked(list);  ///< 清理时还需验证清单本身。
    if (!handle || !actual.emplace(inventoryName, fileDigest(handle.get())).second ||
        !actual.count(L"easykiconverter.exe") || !actual.count(L"easyki-update-worker.exe") ||
        !actual.count(L"easyki-log-worker.exe") || !actual.count(L"distribution.json"))
        return false;
    files = std::move(actual);
    return true;
}

/**
 * @brief 只清理摘要不变的交付文件和由此产生的空目录。
 */
void cleanupInventory(const fs::path& path, const Inventory& files) {
    if (!plain(path, true) || !safeParents(path))
        return;
    std::set<fs::path, std::greater<fs::path>> dirs;  ///< 仅尝试移除由已确认文件推导出的空目录。
    for (const auto& [name, hash] : files) {
        if (!safeRelative(name))
            continue;
        const auto entry = path / name;  ///< 每个候选文件都重新打开并核实摘要。
        if (removeOwned(entry, hash)) {
            for (auto parent = entry.parent_path(); parent != path; parent = parent.parent_path())
                dirs.insert(parent);
        }
    }
    for (const auto& dir : dirs) {
        if (safeParents(dir) && plain(dir, true))
            RemoveDirectoryW(dir.c_str());
    }
    RemoveDirectoryW(path.c_str());
}

/**
 * @brief 将便携包展开到独占目录并核对完整文件清单。
 */
bool unpack(HANDLE package, const fs::path& path, Inventory& files) {
    LARGE_INTEGER size{};  ///< 限制压缩包本身的大小。
    if (!GetFileSizeEx(package, &size) || size.QuadPart <= 0 || size.QuadPart > (1LL << 30) || !safeParents(path) ||
        !CreateDirectoryW(path.c_str(), nullptr))
        return false;
    mz_zip_archive archive{};  ///< 从已锁定的文件句柄读取。
    archive.m_pRead = readZip;
    archive.m_pIO_opaque = package;
    Inventory created;  ///< 仅记录由本次独占创建的文件。
    if (mz_zip_reader_init(&archive, size.QuadPart, 0)) {
        const bool ok = extract(archive, path, created);  ///< 校验所有归档成员。
        mz_zip_reader_end(&archive);
        if (ok && loadInventory(path, files) && created == files)
            return true;
    }
    cleanupInventory(path, created);
    return false;
}

namespace {
/**
 * @brief 判断单个字符是否为十进制数字。
 * @param c 待检查字符。
 */
bool isDigit(wchar_t c) {
    return c >= L'0' && c <= L'9';
}

/**
 * @brief 识别 Portable 构造命名的 .easyki-<进程>-<滴答>.old/.new 残留目录名。
 * @param name 目录项文件名。
 * @param prefix 主目录文件名加固定中缀。
 * @param backup 输出该残留是否为旧版备份。
 */
bool swapLeftover(const std::wstring& name, const std::wstring& prefix, bool& backup) {
    if (name.size() <= prefix.size() || name.compare(0, prefix.size(), prefix) != 0)
        return false;
    const auto stamp = name.substr(prefix.size());  ///< 进程号、滴答计数与后缀部分。
    const auto split = stamp.find(L'-');  ///< 进程号与滴答计数的分隔符。
    std::wstring::size_type dot = std::wstring::npos;  ///< 后缀点号位置。
    if (split != std::wstring::npos) {
        const std::wstring::size_type after = split;  ///< 从分隔符之后开始查找点号。
        dot = stamp.find(L'.', after);
    }
    // 空的进程号或滴答段同样拒绝，避免把用户目录误认成残留。
    if (split == std::wstring::npos || dot == std::wstring::npos || split == 0 || dot == split + 1 ||
        !std::all_of(stamp.begin(), stamp.begin() + split, isDigit) ||
        !std::all_of(stamp.begin() + split + 1, stamp.begin() + dot, isDigit))
        return false;
    const auto suffix = stamp.substr(dot);  ///< 仅接受固定两种后缀。
    backup = suffix == L".old";
    return backup || suffix == L".new";
}
}  // namespace

/**
 * @brief 进程中断后恢复便携切换残留：主目录缺失时还原自校验通过的旧版备份。
 * @param root 便携主程序所在目录。
 * @return 主目录最终可用时返回真；无法确认归属的残留一律保留。
 */
bool recoverPortableSwap(const fs::path& root) {
    if (!safeParents(root) || !plain(root.parent_path(), true))
        return false;
    const auto prefix = root.filename().native() + L".easyki-";  ///< 与 Portable 构造的命名一致。
    std::error_code error;  ///< 遍历失败时不基于半成品状态做决定。
    fs::directory_iterator entry(root.parent_path(), error);
    std::vector<fs::path> leftovers;  ///< 名称符合约定的残留候选。
    for (fs::directory_iterator end; !error && entry != end; entry.increment(error)) {
        bool backup = false;  ///< 仅用于后缀分类。
        if (swapLeftover(entry->path().filename().native(), prefix, backup) && plain(entry->path(), true))
            leftovers.push_back(entry->path());
    }
    std::sort(leftovers.begin(), leftovers.end());  ///< 恢复顺序确定，结果可复现。
    if (!plain(root, true)) {
        // 主目录缺失时只还原自校验通过的旧版备份，不采纳未经健康确认的新版暂存。
        for (const auto& leftover : leftovers) {
            const auto name = leftover.filename().native();  ///< 仅旧版备份可作为还原来源。
            Inventory files;  ///< 备份必须仍与自身清单完全一致。
            if (name.size() >= 4 && name.compare(name.size() - 4, 4, L".old") == 0 && loadInventory(leftover, files) &&
                change(leftover, root))
                break;
        }
        // 还原失败时备份可能是唯一副本，此时不得进入清理循环，防止误删后无法恢复。
        if (!plain(root, true))
            return false;
    }
    for (const auto& leftover : leftovers) {
        Inventory files;  ///< 只回收清单自校验通过的残留目录，其余一律保留。
        if (plain(leftover, true) && loadInventory(leftover, files))
            cleanupInventory(leftover, files);
    }
    return plain(root, true);
}

Portable::Portable(const fs::path& directory) : m_root(directory) {
    const auto suffix = L".easyki-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                        std::to_wstring(GetTickCount64());  ///< 不复用中断的上次目录。
    m_stage = directory.native() + suffix + L".new";
    m_backup = directory.native() + suffix + L".old";
}

Portable::~Portable() {
    if (!m_active && !m_after.empty())
        cleanupInventory(m_stage, m_after);
}

/**
 * @brief 验证原安装清单并将目标归档解压到同级目录。
 */
bool Portable::prepare(HANDLE archive) {
    return safeParents(m_root) && plain(m_root, true) && loadInventory(m_root, m_before) &&
           unpack(archive, m_stage, m_after);
}

/**
 * @brief 在主进程退出后重新核对双方清单并执行原子改名。
 */
bool Portable::activate() {
    Inventory current, staged;  ///< 主程序退出以后复查交付文件并迁移用户内容。
    if (m_moved || m_active || !loadInventory(m_root, current) || current != m_before ||
        !loadInventory(m_stage, staged) || staged != m_after || !exactStage(m_stage, m_after) ||
        !preserveExtras(m_root, m_stage, m_before, m_after) || !change(m_root, m_backup))
        return false;
    m_moved = true;
    if (!change(m_stage, m_root)) {
        m_moved = !change(m_backup, m_root);
        return false;
    }
    m_active = true;
    return true;
}

/**
 * @brief 确认旧版备份仍完整后才允许恢复原目录。
 */
bool Portable::rollback() {
    Inventory backup;  ///< 禁止恢复不再可信的备份。
    if (!m_moved || !m_active || !loadInventory(m_backup, backup) || backup != m_before || !change(m_root, m_stage))
        return false;
    if (!change(m_backup, m_root)) {
        change(m_stage, m_root);
        return false;
    }
    m_moved = false;
    m_active = false;
    return true;
}

/**
 * @brief 新版本健康检查完成后仅删除受管备份。
 */
void Portable::complete() {
    if (m_active && m_moved)
        cleanupInventory(m_backup, m_before);
}
}  // namespace EasyKiConverter::Install::Native
