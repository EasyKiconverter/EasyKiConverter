/**
 * @file UpdateCatalog.h
 * @brief 发布身份、清单传输与独立授权。仅对本机平台生成受限的候选项。
 */
#pragma once

#include "UpdateDownloadService.h"

#include <QJsonArray>

#include <functional>

namespace EasyKiConverter {

/** @brief 系统分发身份来自运行环境，绝不采纳发布记录中的安装命令。 */
struct UpdateDistribution {
    QString platform;  ///< 系统。
    QString architecture;  ///< 二进制架构。
    QString type;  ///< 分发类型。
    QString channel;  ///< 当前二进制的通道。

    /** @brief 从系统和受限身份文件中读取分发类型。 */
    static UpdateDistribution local();
};

/** @brief 仅服务持有已认证原文；QML 只能选择版本号。 */
struct UpdateCandidate {
    UpdateDistribution host;  ///< 发起请求时的安装身份。
    QString channel;  ///< 目标通道。
    QString version;  ///< 目标展示版本。
    QString transactionId;  ///< 安装准备前生成，与恢复点及最终结果共享。
    QString tag;  ///< 原始发布标签。
    UpdateAsset asset;  ///< 唯一制品。
    QByteArray manifest;  ///< 已签名清单原文。
    QByteArray signature;  ///< 分离签名。
    qint64 sequence = 0;  ///< 发布序列。

    /** @brief 自动更新必须匹配本通道已认证的版本与发布序列下限。 */
    bool meetsFloor(const QJsonObject& prefs) const;
    /** @brief 复核签名和本地防重放下限。 */
    bool valid(quint64 minimum) const;
    /** @brief 生成严格限定的仓库下载地址。 */
    QUrl url(const QString& name) const;
    /** @brief 匹配资产并要求清单及签名成对发布。 */
    bool match(const QJsonArray& assets);
    /**
     * @brief 提取普通发布中仅允许用户主动下载的唯一制品，不赋予安装权限。
     * @param release 来自官方接口的当前发布记录。
     */
    UpdateAsset manualAsset(const QJsonObject& release) const;
    /**
     * @brief 统一判定本地下载是否仍对应目标版本的唯一制品。
     * @param version 目标展示版本。
     * @param asset 待核对的本地制品身份。
     */
    bool matchesDownload(const QString& version, const UpdateAsset& asset) const;
};

/** @brief 顺序下载清单和签名，限制每一跳的域名、超时及字节数。 */
class UpdateCatalog : public QObject {
public:
    /** @brief 默认复用受控网络客户端，测试可注入模拟客户端。 */
    explicit UpdateCatalog(INetworkClient* network = nullptr);
    /** @brief 仅当两个规范文件都存在且通过验证时返回已授权的候选。 */
    void fetch(UpdateCandidate candidate, std::function<void(UpdateCandidate)> done);

private:
    /** @brief 下载单项元数据，重定向只允许跳往官方发布资产域名。 */
    void read(const QUrl& url, int limit, std::function<void(QByteArray)> done, bool redirected = false);
    INetworkClient* m_network;  ///< 注入的网络客户端，为空时使用 NetworkClient 单例。
};
}  // namespace EasyKiConverter
