/**
 * @file LinuxUpdateFiles.h
 * @brief 在受控目录内保存同一文件系统上的暂存文件，校验身份后原子交换。
 */
#pragma once

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace EasyKiConverter::LinuxUpdate {

/**
 * @brief 独占一个描述符，退出作用域后确保释放。
 */
class Descriptor {
public:
    /**
     * @brief 接收文件描述符所有权，不复制或跨进程继承。
     */
    explicit Descriptor(int fd = -1) : value(fd) {}

    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;

    ~Descriptor() {
        if (value >= 0)
            ::close(value);
    }

    int value;  ///< 负值表示尚未打开。
};

/**
 * @brief 拒绝路径别名、其他用户所有的文件及可被其他用户修改的目录。
 */
inline bool privatePath(const QString& path, bool directory) {
    struct stat entry{};  ///< 不跟随末级链接。
    if (path.isEmpty() || !QDir::isAbsolutePath(path) || QFileInfo(path).canonicalFilePath() != path ||
        ::lstat(QFile::encodeName(path).constData(), &entry) != 0 || entry.st_uid != ::geteuid() ||
        (entry.st_mode & (S_IWGRP | S_IWOTH | S_ISUID | S_ISGID)))
        return false;
    return directory ? S_ISDIR(entry.st_mode) : S_ISREG(entry.st_mode) && entry.st_nlink == 1;
}

/**
 * @brief 确认目录中的文件仍然是本进程打开的那个对象。
 */
inline bool sameFile(int directory, const QByteArray& name, int descriptor) {
    struct stat actual{}, held{};  ///< 同时核对设备号、索引号和硬链接计数。
    return ::fstatat(directory, name.constData(), &actual, AT_SYMLINK_NOFOLLOW) == 0 &&
           ::fstat(descriptor, &held) == 0 && S_ISREG(actual.st_mode) && actual.st_nlink == 1 &&
           actual.st_ino == held.st_ino && actual.st_dev == held.st_dev;
}

/**
 * @brief 普通实例共享锁，取消交接时也使用此操作恢复共享。
 * @param fd 已打开的安装文件。
 */
inline bool shareInstance(int fd) {
    return ::flock(fd, LOCK_SH | LOCK_NB) == 0;
}

/**
 * @brief 按安装文件身份登记实例，不依赖用户目录、进程名称和临时挂载点。
 * @param path 原生安装的程序文件或外层镜像。
 */
inline int openInstance(const QString& path) {
    const auto name = QFile::encodeName(path);  ///< 针对同一对象加锁并复核，防止路径发生替换。
    Descriptor file(::open(name.constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    if (file.value < 0 || !shareInstance(file.value) || !sameFile(AT_FDCWD, name, file.value))
        return -1;
    // 避免调用方未打开标准流时将安装文件误用作输入输出。
    return ::fcntl(file.value, F_DUPFD_CLOEXEC, 3);
}

/**
 * @brief 只能在其他实例均已退出且当前安装未被替换时接管。
 * @param fd 由发起进程和助手共享的文件描述符。
 * @param path 期望安装位置。
 */
inline bool reserveInstance(int fd, const QString& path) {
    if (fd < 0)
        return false;
    if (::flock(fd, LOCK_EX | LOCK_NB) == 0 && sameFile(AT_FDCWD, QFile::encodeName(path), fd))
        return true;
    // Linux 转换失败时可能已释放原锁，必须重新登记。
    shareInstance(fd);
    return false;
}

/**
 * @brief 分块校验已打开的文件，选填目标时同步复制，禁止混用不同内容。
 */
inline QByteArray digestFile(int descriptor, int output = -1, qint64 expectedSize = -1) {
    struct stat entry{};  ///< 文件长度不允许超过下载服务的限制。
    if (::fstat(descriptor, &entry) != 0 || !S_ISREG(entry.st_mode) || entry.st_size <= 0 ||
        entry.st_size > (1LL << 30) || (expectedSize >= 0 && entry.st_size != expectedSize) ||
        ::lseek(descriptor, 0, SEEK_SET) < 0)
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);  ///< 只保留分块缓冲区和摘要。
    char bytes[64 * 1024];  ///< 固定上限。
    qint64 total = 0;  ///< 实际读取长度。
    while (true) {
        const ssize_t count = ::read(descriptor, bytes, sizeof(bytes));  ///< 零表示到达文件末尾。
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0 || total + count > entry.st_size)
            return {};
        if (count == 0)
            break;
        total += count;
        hash.addData(QByteArrayView(bytes, count));
        if (output < 0)
            continue;
        ssize_t offset = 0;  ///< 短写需要继续。
        while (offset < count) {
            const auto written = ::write(output, bytes + offset, count - offset);  ///< 磁盘不足时立即失败。
            if (written < 0 && errno == EINTR)
                continue;
            if (written <= 0)
                return {};
            offset += written;
        }
    }
    return total == entry.st_size ? hash.result() : QByteArray{};
}

/**
 * @brief 按 ELF 文件头确认 AppImage 类型及 CPU 架构。
 */
inline bool imageHeader(int descriptor, const QString& architecture) {
    unsigned char header[20]{};  ///< ELF 类型、AppImage 类型和目标机器。
    if (::pread(descriptor, header, sizeof(header), 0) != sizeof(header) || header[0] != 0x7f || header[1] != 'E' ||
        header[2] != 'L' || header[3] != 'F' || header[4] != 2 || header[5] != 1 || header[8] != 'A' ||
        header[9] != 'I' || header[10] != 2 || header[19] != 0)
        return false;
    return (architecture == "x86_64" && header[18] == 62) || (architecture == "arm64" && header[18] == 183);
}

/**
 * @brief 仅替换单个已验证的 AppImage，保留原文件作为回退点。
 *
 * 有意保留不明状态的文件，不递归清理目录。无法交换时不改动旧文件。
 */
class ImageExchange {
public:
    /**
     * @brief 使用同目录的独占暂存文件，继承原文件的可执行权限。
     */
    bool stage(const QString& path,
               const QString& source,
               const QString& cpu,
               qint64 size,
               const QByteArray& expected) {
        const QFileInfo target(path);  ///< 固定当前镜像的父目录和基本名。
        if (!privatePath(path, false) || !target.isExecutable() || !privatePath(target.path(), true) ||
            !privatePath(source, false) || expected.size() != 32 || m_directory.value >= 0)
            return false;
        m_directory.value =
            ::open(QFile::encodeName(target.path()).constData(), O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        m_name = QFile::encodeName(target.fileName());
        m_old.value = ::openat(m_directory.value, m_name.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        struct stat old{};  ///< 不复制特殊权限位。
        if (::fstat(m_old.value, &old) || !imageHeader(m_old.value, cpu))
            return false;
        m_before = digestFile(m_old.value);
        if (m_before.size() != 32)
            return false;
        m_after = expected;
        m_backup = ".easyki-swap-" + m_before.toHex() + "-" + m_after.toHex();
        Descriptor package(::open(QFile::encodeName(source).constData(),
                                  O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK));  ///< 下载文件。
        if (!imageHeader(package.value, cpu))
            return false;
        m_new.value =
            ::openat(m_directory.value, m_backup.constData(), O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (m_new.value < 0 || digestFile(package.value, m_new.value, size) != expected ||
            ::fchmod(m_new.value, old.st_mode & 0777) || ::fsync(m_new.value))
            return false;
        // 运行中的程序不能持有新镜像的写句柄，否则执行时会返回 ETXTBSY。
        Descriptor readOnly(::openat(m_directory.value, m_backup.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
        if (!sameFile(m_directory.value, m_backup, readOnly.value) ||
            !sameFile(m_directory.value, m_backup, m_new.value))
            return false;
        std::swap(m_new.value, readOnly.value);
        return ::fsync(m_directory.value) == 0;
    }

    /**
     * @brief 交换和回滚都先复核原件与制品内容。
     */
    bool exchange() {
        // 健康确认超时并不代表新进程已经退出，无法独占时保留旧镜像供人工恢复。
        if (m_installed && ::flock(m_new.value, LOCK_EX | LOCK_NB) != 0)
            return false;
        if (!sameFile(m_directory.value, m_name, m_installed ? m_new.value : m_old.value) ||
            !sameFile(m_directory.value, m_backup, m_installed ? m_old.value : m_new.value) ||
            digestFile(m_old.value) != m_before || digestFile(m_new.value) != m_after)
            return false;
#ifdef SYS_renameat2
        if (::syscall(SYS_renameat2,
                      m_directory.value,
                      m_name.constData(),
                      m_directory.value,
                      m_backup.constData(),
                      RENAME_EXCHANGE) != 0)
            return false;
        m_installed = !m_installed;
        return ::fsync(m_directory.value) == 0;
#else
        return false;
#endif
    }

    /**
     * @brief 健康检查通过后才清理原件，身份异常时保留备份。
     */
    bool complete() {
        if (!m_installed || !sameFile(m_directory.value, m_name, m_new.value) ||
            !sameFile(m_directory.value, m_backup, m_old.value) || digestFile(m_old.value) != m_before ||
            digestFile(m_new.value) != m_after)
            return false;
        return ::unlinkat(m_directory.value, m_backup.constData(), 0) == 0 && ::fsync(m_directory.value) == 0;
    }

    /**
     * @brief 指示交换是否已经发生，避免把已修改的目录当作原始状态。
     */
    bool installed() const {
        return m_installed;
    }

    /**
     * @brief 只对事务记录暴露基本名，不接受外部指定的备份路径。
     */
    QString backup() const {
        return QString::fromLatin1(m_backup);
    }

    ~ImageExchange() {
        // 仅清理自己创建且仍是同一对象的暂存文件，绝不删除可能是用户原件的备份。
        if (!m_installed && sameFile(m_directory.value, m_backup, m_new.value))
            ::unlinkat(m_directory.value, m_backup.constData(), 0);
    }

private:
    Descriptor m_directory;  ///< 目录锚点。
    Descriptor m_old;  ///< 初始镜像句柄。
    Descriptor m_new;  ///< 目标镜像句柄。
    QByteArray m_name;  ///< 正在执行的镜像名。
    QByteArray m_backup;  ///< 临时备份基本名。
    QByteArray m_before;  ///< 原件摘要。
    QByteArray m_after;  ///< 目标摘要。
    bool m_installed = false;  ///< 只有交换成功后才进入此状态。
};
}  // namespace EasyKiConverter::LinuxUpdate
