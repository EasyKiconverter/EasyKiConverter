/**
 * @file UpdateStoragePath.h
 * @brief 为更新下载和恢复点限定可用的本地根目录。
 */
#pragma once

#include <QDir>
#include <QFileInfo>

namespace EasyKiConverter {
/**
 * @brief 仅解析 macOS 已知的系统别名，创建目录前拒绝用户链接和非目录父项。
 * @param path 来自系统位置或测试夹具的干净绝对路径。
 * @return 保留原路径后缀的本地目录，非法路径返回空串。
 */
inline QString updateStorageRoot(QString path) {
    if (path.isEmpty() || !QDir::isAbsolutePath(path) || QDir::cleanPath(path) != path)
        return {};
#ifdef Q_OS_MACOS
    // 不能对完整路径调用 canonicalFilePath 后直接放行，否则会掩盖用户创建的符号链接。
    for (const auto& prefix : {QStringLiteral("/var"), QStringLiteral("/tmp")}) {
        if (!path.startsWith(prefix + '/'))
            continue;
        const QFileInfo alias(prefix);  ///< 只接受系统根目录下指向固定实体目录的别名。
        const auto expected = QStringLiteral("/private") + prefix;  ///< 不采纳链接提供的任意目标。
        if (alias.isSymLink()) {
            if (alias.symLinkTarget() != expected || alias.canonicalFilePath() != expected)
                return {};
            path.prepend(QStringLiteral("/private"));
        }
        break;
    }
#endif
    // mkpath 也可能穿过链接。先沿原始路径逐级检查，允许尚未创建的尾部目录。
    QFileInfo entry(path);  ///< 不对用户控制的路径组件解引用后再比较。
    while (true) {
        if (entry.isSymLink() || entry.isJunction() || (entry.exists() && !entry.isDir()))
            return {};
        if (entry.isRoot())
            return path;
        const auto parent = entry.absolutePath();  ///< 仅按路径结构向上移动。
        if (parent.isEmpty() || parent == entry.absoluteFilePath())
            return {};
        entry.setFile(parent);
    }
}
}  // namespace EasyKiConverter
