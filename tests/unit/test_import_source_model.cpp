#include "core/LanguageManager.h"
#include "services/ConfigService.h"
#include "services/LibraryImportService.h"
#include "ui/viewmodels/ImportSourceModel.h"

#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace EasyKiConverter;

class TestImportSourceModel final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanup();

    /**
     * @brief 验证默认列表暴露 EasyEDA 元件与 KiCad 符号库输入目标。
     */
    void exposesDefaultSources() {
        // model：被测输入目标模型。
        ImportSourceModel model;

        // sources：可见输入格式集合。
        const QVariantList sources = model.availableSources();
        QCOMPARE(sources.size(), 2);
        QCOMPARE(sources.at(0).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("easyeda"));
        QCOMPARE(sources.at(0).toMap().value(QStringLiteral("contentKind")).toString(), QStringLiteral("component"));
        QCOMPARE(sources.at(1).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("kicad-symbol-lib"));
        QCOMPARE(sources.at(1).toMap().value(QStringLiteral("contentKind")).toString(), QStringLiteral("library"));
        QCOMPARE(model.currentIndex(), 0);
        QCOMPARE(model.currentSourceId(), QStringLiteral("easyeda"));
        QCOMPARE(model.currentContentKind(), QStringLiteral("component"));
        QVERIFY(model.nameFilters().isEmpty());
    }

    /**
     * @brief 验证文件库输入目标暴露扩展名过滤器与 library 内容类型。
     */
    void exposesKicadLibraryFilters() {
        // model：被测输入目标模型。
        ImportSourceModel model;
        model.setCurrentIndex(1);
        QCOMPARE(model.currentSourceId(), QStringLiteral("kicad-symbol-lib"));
        QCOMPARE(model.currentContentKind(), QStringLiteral("library"));
        QVERIFY(model.nameFilters().join(QLatin1Char(' ')).contains(QStringLiteral("*.kicad_sym")));
    }

    /**
     * @brief 验证文件库输入目标 ID 与 ImporterRegistry 中已挂接解析回调的导入器一致。
     */
    void librarySourceIdsMatchImporterRegistry() {
        // model：被测输入目标模型。
        ImportSourceModel model;
        // registryIds：注册表中已支持解析的导入器 ID 集合。
        QSet<QString> registryIds;
        {
            // service：提供导入器注册表的导入服务。
            LibraryImportService service;
            for (const Parser::ImporterDescriptor& importer : service.registry().importers()) {  // 当前导入器描述。
                if (importer.parse) {
                    registryIds.insert(importer.id);
                }
            }
        }

        // libraryIds：模型暴露的文件库输入目标 ID 集合。
        QSet<QString> libraryIds;
        for (const QVariant& item : model.availableSources()) {  // 当前输入格式元数据。
            if (item.toMap().value(QStringLiteral("contentKind")).toString() == QStringLiteral("library")) {
                libraryIds.insert(item.toMap().value(QStringLiteral("id")).toString());
            }
        }
        QCOMPARE(libraryIds, registryIds);
    }

    /**
     * @brief 验证输入格式切换更新当前选择并按稳定 ID 持久化与恢复。
     */
    void switchesAndPersistsSelectedSource() {
        // injected：注入的多输入格式列表。
        const QVariantList injected = {
            QVariantMap{{QStringLiteral("id"), QStringLiteral("kicad-symbol-lib")},
                        {QStringLiteral("displayName"), QStringLiteral("KiCad Symbol Library")},
                        {QStringLiteral("description"), QStringLiteral(".kicad_sym")},
                        {QStringLiteral("extensions"), QVariantList{QStringLiteral(".kicad_sym")}}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("other-lib")},
                        {QStringLiteral("displayName"), QStringLiteral("Other Library")},
                        {QStringLiteral("description"), QStringLiteral(".other")},
                        {QStringLiteral("extensions"), QVariantList{QStringLiteral(".other")}}},
        };

        // firstModel：首次运行中切换输入格式的模型。
        ImportSourceModel firstModel;
        firstModel.setSources(injected);
        QCOMPARE(firstModel.currentIndex(), 0);
        QCOMPARE(firstModel.currentSourceId(), QStringLiteral("kicad-symbol-lib"));
        firstModel.setCurrentIndex(1);
        QCOMPARE(firstModel.currentSourceId(), QStringLiteral("other-lib"));
        QCOMPARE(firstModel.nameFilters().join(QLatin1Char(' ')).contains(QStringLiteral("*.other")), true);
        QCOMPARE(ConfigService::instance()->getImportSourceFormatId(), QStringLiteral("other-lib"));

        // restoredModel：模拟下次启动时重新创建的模型。
        ImportSourceModel restoredModel;
        restoredModel.setSources(injected);
        QCOMPARE(restoredModel.currentSourceId(), QStringLiteral("other-lib"));
        QCOMPARE(restoredModel.currentIndex(), 1);

        // 无效索引不改变当前选择。
        restoredModel.setCurrentIndex(-1);
        QCOMPARE(restoredModel.currentIndex(), 1);
        restoredModel.setCurrentIndex(99);
        QCOMPARE(restoredModel.currentIndex(), 1);
    }

    /**
     * @brief 验证语言切换后输入目标显示名称跟随更新。
     */
    void reloadsDisplayNamesOnLanguageChange() {
        // model：被测输入目标模型。
        ImportSourceModel model;
        // namesBefore：切换语言前的显示名称列表。
        QStringList namesBefore;
        for (const QVariant& item : model.availableSources()) {  // 当前输入格式元数据。
            namesBefore.append(item.toMap().value(QStringLiteral("displayName")).toString());
        }
        QVERIFY(!namesBefore.isEmpty());

        // spy：观察当前输入目标变更信号。
        QSignalSpy spy(&model, &ImportSourceModel::currentSourceChanged);
        // languageManager：全局语言管理器。
        EasyKiConverter::LanguageManager* languageManager = EasyKiConverter::LanguageManager::instance();
        // previousLanguage：测试前语言，结束后恢复。
        const QString previousLanguage = languageManager->currentLanguage();
        languageManager->setLanguage(
            previousLanguage == QStringLiteral("en") ? QStringLiteral("zh_CN") : QStringLiteral("en"), true);
        QVERIFY(spy.count() >= 1);

        // namesAfter：切换语言后的显示名称列表。
        QStringList namesAfter;
        for (const QVariant& item : model.availableSources()) {  // 当前输入格式元数据。
            namesAfter.append(item.toMap().value(QStringLiteral("displayName")).toString());
        }
        QCOMPARE(namesAfter.size(), namesBefore.size());
        // 显示名称经 QCoreApplication::translate，切换语言后源文标识保持稳定。
        QCOMPARE(model.currentContentKind(), QStringLiteral("component"));
        languageManager->setLanguage(previousLanguage, true);
    }

private:
    // m_configDirectory：测试期间持久化配置使用的隔离目录。
    QTemporaryDir m_configDirectory;
};

/**
 * @brief 初始化输入目标模型测试使用的隔离配置。
 */
void TestImportSourceModel::initTestCase() {
    QVERIFY(m_configDirectory.isValid());

    // configPath：测试期间 ConfigService 使用的隔离配置文件路径。
    const QString configPath = m_configDirectory.filePath(QStringLiteral("config.json"));
    // config：测试使用的配置服务实例。
    ConfigService* config = ConfigService::instance();
    QVERIFY(config->saveConfig(configPath));
    QVERIFY(config->loadConfig(configPath));
    config->resetToDefaults();
}

/**
 * @brief 恢复输入目标模型测试的默认配置状态。
 */
void TestImportSourceModel::cleanup() {
    // config：测试使用的配置服务实例。
    ConfigService* config = ConfigService::instance();
    config->resetToDefaults();
}

QTEST_GUILESS_MAIN(TestImportSourceModel)
#include "test_import_source_model.moc"
