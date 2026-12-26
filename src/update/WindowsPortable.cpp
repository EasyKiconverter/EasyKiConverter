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
    const auto handle = readLocked(list);  ///< 解析和计算清单摘要期间禁止替换同名文件。
    if (!handle || !readSmall(list, raw, 8 << 20))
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
    const auto digest = fileDigest(handle.get());  ///< 拒绝不完整的清单摘要。
    if (digest.size() != 64 || !actual.emplace(inventoryName, digest).second || !actual.count(L"easykiconverter.exe") ||
        !actual.count(L"easyki-update-worker.exe") || !actual.count(L"easyki-log-worker.exe") ||
        !actual.count(L"distribution.json"))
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
 * @brief 只从本机根目录和已验证的事务标识构造同级目录。
 */
fs::path swapPath(const fs::path& root, const std::string& id, const wchar_t* suffix) {
    return root.native() + L".easyki-" + wide(id) + suffix;
}

/**
 * @brief 只有路径确实不存在才允许尝试还原，拒绝占用、权限错误和重解析点。
 */
bool missing(const fs::path& path) {
    return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND;
}

/**
 * @brief 同时校验文件清单本身和全部受管文件。
 */
bool matches(const fs::path& path, const std::string& expected, Inventory& files) {
    return loadInventory(path, files) && expected.size() == 64 && files.at(inventoryName) == expected;
}
}  // namespace

UpdateLocks::UpdateLocks(const Location& where, DWORD parent)
    : transaction(exclusive(mutexName(where, L"Transaction"))) {
    if (!transaction)
        return;
    gate = exclusive(mutexName(where, L"Updating"));
    if (!gate || otherInstances(where, parent) || occupied(mutexName(where, L"Installing"))) {
        gate.reset();
        transaction.reset();
    }
}

/**
 * @brief 只恢复有明确记录的上一笔事务，不按文件名遍历猜测备份的归属。
 */
bool recoverPortableSwap(const Location& where,
                         const std::string& distribution,
                         const UpdateLocks& locks,
                         const std::function<bool(const fs::path&)>& verify) {
    if (!locks)
        return false;
    if (distribution != "portable")
        return distribution == "installer";
    const auto& root = where.directory;  ///< 原应用所在的固定位置。
    const auto record = where.records / "portable.swap";  ///< 只允许由同目录事务写入。
    if (!safeParents(root) || !safeParents(record))
        return false;
    Inventory current;  ///< 确保普通目录并核对文件内容。
    if (missing(record))
        return loadInventory(root, current) && verify(root);
    std::string raw, id, before, after;  ///< 记录只含标识和两份清单的摘要。
    if (!readSmall(record, raw, 256))
        return false;
    std::istringstream input(raw);  ///< 不接受路径、额外字段或截断记录。
    if (!std::getline(input, id) || !std::getline(input, before) || !std::getline(input, after) ||
        !validTransactionId(id) || before.size() != 64 || after.size() != 64 ||
        (before + after).find_first_not_of("0123456789abcdef") != std::string::npos || raw.back() != '\n' ||
        input.peek() != std::char_traits<char>::eof())
        return false;
    std::string recorded;  ///< 交叉核对持久事务，孤立或被替换的切换记录不能授权改动。
    const auto state = transactionState(where, &recorded);  ///< 仅允许匹配的历史事务参与恢复。
    if (recorded != id || id.empty())
        return false;
    const auto backup = swapPath(root, id, L".old");  ///< 仅对应记录中的旧版本。
    const auto stage = swapPath(root, id, L".new");  ///< 与备份来自同一事务。
    Inventory oldFiles, newFiles;  ///< 未能完整验证时不执行清理。
    if (missing(root)) {
        if (!matches(backup, before, oldFiles) || !verify(backup) || !change(backup, root))
            return false;
    }
    if (!loadInventory(root, current) || !verify(root))
        return false;
    const bool hasBackup = !missing(backup);  ///< 没有备份也不能把未确认的新版视作恢复成功。
    if (hasBackup || current.at(inventoryName) != before) {
        if (state != "completed" || current.at(inventoryName) != after)
            return false;
        if (hasBackup) {
            if (!matches(backup, before, oldFiles))
                return false;
            cleanupInventory(backup, oldFiles);
        }
    }
    if (!missing(stage) && matches(stage, after, newFiles))
        cleanupInventory(stage, newFiles);
    return DeleteFileW(record.c_str()) != FALSE;
}

Portable::Portable(const Location& where, const std::string& id, const UpdateLocks& locks)
    : m_locks(locks), m_id(id), m_record(where.records / "portable.swap"), m_root(where.directory) {
    if (validTransactionId(id)) {
        m_stage = swapPath(m_root, id, L".new");
        m_backup = swapPath(m_root, id, L".old");
    }
}

Portable::~Portable() {
    if (m_locks && !m_active && !m_moved && !m_after.empty())
        cleanupInventory(m_stage, m_after);
}

/**
 * @brief 验证原安装清单并将目标归档解压到同级目录。
 */
bool Portable::prepare(HANDLE archive) {
    return m_locks && !m_stage.empty() && missing(m_backup) && missing(m_record) && safeParents(m_root) &&
           plain(m_root, true) && loadInventory(m_root, m_before) && unpack(archive, m_stage, m_after);
}

/**
 * @brief 在主进程退出后重新核对双方清单并执行原子改名。
 */
bool Portable::activate() {
    Inventory current, staged;  ///< 主程序退出以后复查交付文件并迁移用户内容。
    if (!m_locks || m_before.empty() || m_after.empty() || m_moved || m_active || !loadInventory(m_root, current) ||
        current != m_before || !loadInventory(m_stage, staged) || staged != m_after || !exactStage(m_stage, m_after) ||
        !preserveExtras(m_root, m_stage, m_before, m_after) || !missing(m_record) ||
        !atomicWrite(m_record, m_id + "\n" + m_before.at(inventoryName) + "\n" + m_after.at(inventoryName) + "\n") ||
        !change(m_root, m_backup))
        return false;
    m_moved = true;
    if (!change(m_stage, m_root)) {
        m_moved = !rollback();
        return false;
    }
    m_active = true;
    return true;
}

/**
 * @brief 确认旧版备份仍完整后才允许恢复原目录。
 */
bool Portable::rollback() {
    Inventory backup, restored;  ///< 只允许恢复本次切换前记录的完整文件集合。
    if (!m_locks || !m_moved || !loadInventory(m_backup, backup) || backup != m_before)
        return false;
    if (!missing(m_root)) {
        Inventory active;  ///< 未知目录和普通文件都不能被移走。
        if (!m_active || !loadInventory(m_root, active) || active != m_after || !change(m_root, m_stage))
            return false;
    }
    // 短暂文件占用可在同一事务内重试。始终优先保留唯一的旧版备份。
    for (int attempt = 0; !change(m_backup, m_root); ++attempt) {
        if (attempt >= 3 || !missing(m_root)) {
            Inventory staged;  ///< 仅放回本次挪出的完整新版，不能把它报告为恢复成功。
            if (m_active && missing(m_root) && loadInventory(m_stage, staged) && staged == m_after)
                change(m_stage, m_root);
            return false;
        }
        Sleep(100);
    }
    if (!loadInventory(m_root, restored) || restored != m_before)
        return false;
    DeleteFileW(m_record.c_str());
    m_moved = false;
    m_active = false;
    Inventory discarded;  ///< 恢复后不清理损坏、被替换或无法确认的暂存目录。
    if (loadInventory(m_stage, discarded) && discarded == m_after)
        cleanupInventory(m_stage, m_after);
    m_after.clear();
    return true;
}

/**
 * @brief 新版本健康检查完成后仅删除受管备份。
 */
void Portable::complete() {
    Inventory current, saved;  ///< 仅在新版本已健康且双方未被修改时回收备份。
    if (m_locks && m_active && m_moved && loadInventory(m_root, current) && current == m_after &&
        loadInventory(m_backup, saved) && saved == m_before) {
        cleanupInventory(m_backup, m_before);
        DeleteFileW(m_record.c_str());
    }
}
}  // namespace EasyKiConverter::Install::Native
