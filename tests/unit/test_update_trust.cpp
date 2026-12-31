/**
 * @file test_update_trust.cpp
 * @brief 独立目标中签名验证真实字节，不链接生产密钥。
 */
#include "core/update/ManifestTrust.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include <monocypher-ed25519.h>

using namespace EasyKiConverter::UpdateTrust;

class TestTrust : public QObject {
    Q_OBJECT
private slots:

    /**
     * @brief 检测平台组合、撤销、时效、重放和签名覆盖范围。
     */
    void matrix() {
        QVERIFY(!configured("unknown"));
        QVERIFY(!allowsManualDownload("unknown"));
        QVERIFY(!allowsManualDownload("stable"));
        QVERIFY(!allowsManualDownload("nightly"));
        QVERIFY(trustedPublisher(std::string(64, 'a')));
        QVERIFY(!trustedPublisher(""));
        for (int index = 1; index <= 4; ++index) {
            const QString channel = index == 3 ? "nightly" : index == 2 ? "beta" : "stable";  ///< 第四把为撤销密钥。
            const QString version = index == 3   ? "3.1.16-dev.20261224.101+git.abcdef012345"
                                    : index == 2 ? "3.2-rc1"
                                                 : "3.1.16";  ///< 目标版本。
            QByteArray seed(32, static_cast<char>(index));  ///< 仅限测试场景。
            uint8_t secret[64]{}, pub[32]{};  ///< 测试密钥对。
            crypto_ed25519_key_pair(secret, pub, reinterpret_cast<uint8_t*>(seed.data()));
            const auto key =
                QCryptographicHash::hash(QByteArray(reinterpret_cast<char*>(pub), 32), QCryptographicHash::Sha256)
                    .toHex();  ///< 公钥标识。
            QMap<QString, QJsonObject> files;  ///< 规范排序。
            const QString digest(64, 'b');  ///< 模拟制品摘要。
            for (const auto os : {"windows", "linux", "macos"})
                for (const auto arch : {"x86_64", "arm64"})
                    for (const auto type : {"installer", "portable", "msix", "appimage", "deb", "rpm", "arch", "dmg"}) {
                        const auto name = QString::fromStdString(packageName(
                            channel.toStdString(), version.toStdString(), os, arch, type));  ///< 单一平台名称。
                        if (!name.isEmpty())
                            files.insert(name,
                                         {{"architecture", arch},
                                          {"platform", os},
                                          {"distribution", type},
                                          {"name", name},
                                          {"sha256", digest},
                                          {"size", 10}});
                    }
            QCOMPARE(files.size(), index == 3 ? 6 : index == 2 ? 4 : 16);
            QJsonArray items;  ///< 完整制品集合。
            for (const auto& item : files)
                items.append(item);
            const auto now = QDateTime::currentSecsSinceEpoch() - 5;  ///< 生效时间。
            const auto ttl = 86400 * (index == 3 ? 7 : index == 2 ? 30 : 90);  ///< 通道有效期。
            QJsonObject body{{"applicationId", "EasyKiConverter"},
                             {"schemaVersion", 1},
                             {"assets", items},
                             {"channel", channel},
                             {"version", version},
                             {"tag", index == 3 ? QString("nightly") : "v" + version},
                             {"commit", "abcdef0123456789abcdef0123456789abcdef01"},
                             {"keyId", QString::fromLatin1(key)},
                             {"sequence", 101},
                             {"issuedAt", now},
                             {"expiresAt", now + ttl}};  ///< 当前清单。
            // 对每个反例重新签名，覆盖签名正确但业务约束错误的情况。
            const auto check = [&](QJsonObject object, int minimum = 101, bool tamper = false, QString selected = {}) {
                const auto data = QJsonDocument(object).toJson(QJsonDocument::Compact);  ///< 原文。
                uint8_t signature[64]{};  ///< 分离签名。
                crypto_ed25519_sign(signature, secret, reinterpret_cast<const uint8_t*>(data.constData()), data.size());
                if (tamper)
                    signature[0] ^= 1;
                const auto sig = QByteArray(reinterpret_cast<char*>(signature), 64).toBase64();  ///< 规范编码。
                const auto name = "EasyKiConverter-" + version + "-windows-x86_64-portable.zip";  ///< 选中目标。
                return verify(data.toStdString(),
                              sig.toStdString(),
                              (selected.isEmpty() ? channel : selected).toStdString(),
                              version.toStdString(),
                              "windows",
                              "x86_64",
                              "portable",
                              name.toStdString(),
                              10,
                              digest.toStdString(),
                              minimum);
            };
            QCOMPARE(check(body), index != 4);
            QVERIFY(!check(body, 102));
            QVERIFY(!check(body, 101, true));
            QVERIFY(!check(body, 101, false, channel == "stable" ? "nightly" : "stable"));
            auto invalid = body;  ///< 未知字段不得影响执行路径。
            invalid["command"] = "ignored";
            QVERIFY(!check(invalid));
            invalid = body;
            invalid["issuedAt"] = now - ttl;
            invalid["expiresAt"] = now;
            QVERIFY(!check(invalid));
            invalid = body;
            items.removeFirst();
            invalid["assets"] = items;
            QVERIFY(!check(invalid));
        }
    }
};
QTEST_GUILESS_MAIN(TestTrust)
#include "test_update_trust.moc"
