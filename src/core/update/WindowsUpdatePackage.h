/**
 * @file WindowsUpdatePackage.h
 * @brief 按安装身份选择 Windows 稳定版浏览器下载链接。
 */
#pragma once

#include <QJsonArray>
#include <QJsonObject>

namespace EasyKiConverter {

/**
 * @brief 只返回唯一匹配的官方制品链接，身份文件不提供安装授权。
 * @param identity 随软件分发的安装身份。
 * @param architecture 当前程序的编译架构。
 * @param current 当前程序的规范化版本。
 * @param release 已通过稳定版检查的发布记录。
 * @return 匹配失败时返回空串，供界面回退到发布页。
 */
inline QString windowsUpdatePackage(const QJsonObject& identity,
                                    const QString& architecture,
                                    const QString& current,
                                    const QJsonObject& release) {
    if (identity["schemaVersion"].toInt() != 1 || identity["applicationId"].toString() != "EasyKiConverter" ||
        identity["platform"].toString() != "windows" || identity["channel"].toString() != "stable" ||
        current.isEmpty() || identity["version"].toString() != current ||
        (architecture != "x86_64" && architecture != "arm64") || identity["architecture"].toString() != architecture)
        return {};

    const QString type = identity["distribution"].toString();  ///< 本机分发类型。
    if (type != "installer" && type != "portable")
        return {};

    const QString tag = release["tag_name"].toString();  ///< 保留原始发布标签用于地址校验。
    const QString version = tag.startsWith('v', Qt::CaseInsensitive) ? tag.mid(1) : tag;  ///< 制品版本。
    const QString suffix = type == "installer" ? "installer.exe" : "portable.zip";  ///< 允许的文件后缀。
    // 文件名必须与打包工作流完全一致。
    const QString name = QStringLiteral("EasyKiConverter-%1-windows-%2-%3").arg(version, architecture, suffix);
    // 只接受当前仓库和当前标签的精确路径。
    const QString expected =
        QStringLiteral("https://github.com/EasyKiconverter/EasyKiConverter/releases/download/%1/%2").arg(tag, name);
    QString selected;  ///< 唯一匹配的浏览器链接。
    const QJsonArray assets = release["assets"].toArray();  ///< 发布制品列表。
    for (const auto& value : assets) {
        const auto asset = value.toObject();  ///< 当前待匹配制品。
        if (asset["name"].toString() != name)
            continue;
        const auto url = asset["browser_download_url"].toString();  ///< 官方制品地址。
        if (!selected.isEmpty() || url != expected)
            return {};
        selected = url;
    }
    return selected;
}

}  // namespace EasyKiConverter
