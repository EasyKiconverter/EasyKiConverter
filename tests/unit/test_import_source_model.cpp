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
     * @brief 验证默认列表暴露 EasyEDA 与全部可解析文件库输入目标。
     */
    void exposesDefaultSources() {
        // model：被测输入目标模型。
        ImportSourceModel model;

        // sources：可见输入格式集合。
        const QVariantList sources = model.availableSources();
        QCOMPARE(sources.size(), 8);
        QCOMPARE(sources.at(0).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("easyeda"));
        QCOMPARE(sources.at(0).toMap().value(QStringLiteral("contentKind")).toString(), QStringLiteral("component"));
        QCOMPARE(sources.at(1).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("kicad-symbol-lib"));
        QCOMPARE(sources.at(1).toMap().value(QStringLiteral("contentKind")).toString(), QStringLiteral("library"));
        QCOMPARE(sources.at(2).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("cadstar-ascii"));
        QCOMPARE(sources.at(3).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("pcad-ascii-pcb"));
        QCOMPARE(sources.at(4).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("xpedition-symbol"));
        QCOMPARE(sources.at(5).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("kicad-footprint"));
        QCOMPARE(sources.at(6).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("xpedition-hkp"));
        QCOMPARE(sources.at(7).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("altium-schlib"));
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
     * @brief 验证语言切换刷新内置显示文本，且不丢失注入目标与当前选中。
     */
    void relocalizesWithoutDroppingInjectedSources() {
        // injected：含自定义目标的注入列表。
        const QVariantList injected = {
            QVariantMap{{QStringLiteral("id"), QStringLiteral("easyeda")},
                        {QStringLiteral("displayName"), QStringLiteral("EasyEDA 元件")},
                        {QStringLiteral("description"), QStringLiteral("LCSC 编号 / BOM 表在线获取")},
                        {QStringLiteral("contentKind"), QStringLiteral("component")}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("kicad-symbol-lib")},
                        {QStringLiteral("displayName"), QStringLiteral("KiCad Symbol Library")},
                        {QStringLiteral("description"), QStringLiteral(".kicad_sym 符号库文件")},
                        {QStringLiteral("contentKind"), QStringLiteral("library")},
                        {QStringLiteral("extensions"), QVariantList{QStringLiteral(".kicad_sym")}}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("custom-lib")},
                        {QStringLiteral("displayName"), QStringLiteral("Custom Library")},
                        {QStringLiteral("description"), QStringLiteral("Injected description")},
                        {QStringLiteral("contentKind"), QStringLiteral("library")},
                        {QStringLiteral("extensions"), QVariantList{QStringLiteral(".custom")}}},
        };

        // model：注入后的输入目标模型。
        ImportSourceModel model;
        model.setSources(injected);
        QCOMPARE(model.availableSources().size(), 3);
        QCOMPARE(model.currentSourceId(), QStringLiteral("easyeda"));
        model.setCurrentIndex(2);
        QCOMPARE(model.currentSourceId(), QStringLiteral("custom-lib"));

        // spy：观察语言切换后的变更信号。
        QSignalSpy spy(&model, &ImportSourceModel::currentSourceChanged);
        // languageManager：全局语言管理器。
        EasyKiConverter::LanguageManager* languageManager = EasyKiConverter::LanguageManager::instance();
        // previousLanguage：测试前语言，结束后恢复。
        const QString previousLanguage = languageManager->currentLanguage();
        const QString targetLanguage =
            previousLanguage == QStringLiteral("en") ? QStringLiteral("zh_CN") : QStringLiteral("en");
        languageManager->setLanguage(targetLanguage, true);
        QVERIFY(spy.count() >= 1);

        // sourcesAfter：语言切换后的输入目标列表。
        const QVariantList sourcesAfter = model.availableSources();
        QCOMPARE(sourcesAfter.size(), 3);
        // 注入的自定义目标仍在，且显示文本不被覆盖。
        QCOMPARE(sourcesAfter.at(2).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("custom-lib"));
        QCOMPARE(sourcesAfter.at(2).toMap().value(QStringLiteral("displayName")).toString(),
                 QStringLiteral("Custom Library"));
        QCOMPARE(sourcesAfter.at(2).toMap().value(QStringLiteral("description")).toString(),
                 QStringLiteral("Injected description"));
        // 内置目标 ID 稳定，显示文本可翻译。
        QCOMPARE(sourcesAfter.at(0).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("easyeda"));
        QCOMPARE(sourcesAfter.at(1).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("kicad-symbol-lib"));
        QCOMPARE(sourcesAfter.at(1).toMap().value(QStringLiteral("displayName")).toString(),
                 QStringLiteral("KiCad Symbol Library"));
        QVERIFY(!sourcesAfter.at(0).toMap().value(QStringLiteral("displayName")).toString().isEmpty());
        QVERIFY(!sourcesAfter.at(0).toMap().value(QStringLiteral("description")).toString().isEmpty());
        // 当前选中目标保持不变。
        QCOMPARE(model.currentSourceId(), QStringLiteral("custom-lib"));
        QCOMPARE(model.currentIndex(), 2);
        QCOMPARE(model.currentContentKind(), QStringLiteral("library"));
        QCOMPARE(model.showLibraryImport(), true);
        QCOMPARE(model.showComponentInput(), false);
        // 持久化配置保持正确。
        QCOMPARE(ConfigService::instance()->getImportSourceFormatId(), QStringLiteral("custom-lib"));

        languageManager->setLanguage(previousLanguage, true);
    }

    /**
     * @brief 验证默认输入目标在中英文切换后仍可解析且选中保持稳定。
     */
    void retranslatesDefaultSources() {
        // model：默认输入目标模型。
        ImportSourceModel model;
        QCOMPARE(model.currentSourceId(), QStringLiteral("easyeda"));
        QCOMPARE(model.showComponentInput(), true);
        QCOMPARE(model.showLibraryImport(), false);

        // languageManager：全局语言管理器。
        EasyKiConverter::LanguageManager* languageManager = EasyKiConverter::LanguageManager::instance();
        // previousLanguage：测试前语言，结束后恢复。
        const QString previousLanguage = languageManager->currentLanguage();
        languageManager->setLanguage(QStringLiteral("en"), true);
        // sourcesEn：英文下的输入目标列表。
        const QVariantList sourcesEn = model.availableSources();
        QCOMPARE(sourcesEn.size(), 8);
        QCOMPARE(sourcesEn.at(0).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("easyeda"));
        QCOMPARE(sourcesEn.at(1).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("kicad-symbol-lib"));
        QVERIFY(!sourcesEn.at(0).toMap().value(QStringLiteral("displayName")).toString().isEmpty());
        QVERIFY(!sourcesEn.at(0).toMap().value(QStringLiteral("description")).toString().isEmpty());
        QVERIFY(!sourcesEn.at(1).toMap().value(QStringLiteral("description")).toString().isEmpty());
        QCOMPARE(model.currentSourceId(), QStringLiteral("easyeda"));

        languageManager->setLanguage(QStringLiteral("zh_CN"), true);
        // sourcesZh：中文下的输入目标列表。
        const QVariantList sourcesZh = model.availableSources();
        QCOMPARE(sourcesZh.size(), 8);
        QCOMPARE(sourcesZh.at(0).toMap().value(QStringLiteral("displayName")).toString(),
                 QStringLiteral("EasyEDA 元件"));
        QCOMPARE(model.currentSourceId(), QStringLiteral("easyeda"));
        QCOMPARE(model.showComponentInput(), true);

        languageManager->setLanguage(previousLanguage, true);
    }

    /**
     * @brief 验证 component / library / 未知 / 空列表下的类型判断边界。
     */
    void classifiesContentKindStrictly() {
        // injected：显式类型与未知类型的混合列表。
        const QVariantList injected = {
            QVariantMap{{QStringLiteral("id"), QStringLiteral("comp-src")},
                        {QStringLiteral("displayName"), QStringLiteral("Comp")},
                        {QStringLiteral("contentKind"), QStringLiteral("component")}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("lib-src")},
                        {QStringLiteral("displayName"), QStringLiteral("Lib")},
                        {QStringLiteral("contentKind"), QStringLiteral("library")}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("mystery")},
                        {QStringLiteral("displayName"), QStringLiteral("Mystery")},
                        {QStringLiteral("contentKind"), QStringLiteral("unknown-kind")}},
            QVariantMap{{QStringLiteral("id"), QStringLiteral("no-kind")},
                        {QStringLiteral("displayName"), QStringLiteral("NoKind")},
                        {QStringLiteral("contentKind"), QString()}},
        };

        // model：注入后的输入目标模型；未知显式类型被拒绝，空类型回退 library。
        ImportSourceModel model;
        model.setSources(injected);
        // mystery 因未知 contentKind 被拒绝；no-kind 空串同样被拒绝（显式非法值）。
        // 注意：缺字段时才回退 library，显式空串属非法。
        QCOMPARE(model.availableSources().size(), 2);

        model.setCurrentIndex(0);
        QCOMPARE(model.currentContentKind(), QStringLiteral("component"));
        QCOMPARE(model.showComponentInput(), true);
        QCOMPARE(model.showLibraryImport(), false);

        model.setCurrentIndex(1);
        QCOMPARE(model.currentContentKind(), QStringLiteral("library"));
        QCOMPARE(model.showComponentInput(), false);
        QCOMPARE(model.showLibraryImport(), true);

        // 未知类型不会映射到 EasyEDA。
        for (const QVariant& item : model.availableSources()) {  // 当前输入格式元数据。
            const QString kind = item.toMap().value(QStringLiteral("contentKind")).toString();  // 当前条目内容类型。
            QVERIFY(kind == QLatin1String("component") || kind == QLatin1String("library"));
        }
    }

    /**
     * @brief 验证空来源列表不展示任何输入卡片。
     */
    void emptySourceListShowsNoInputCards() {
        // model：注入空列表的输入目标模型。
        ImportSourceModel model;
        model.setSources({});
        QCOMPARE(model.availableSources().size(), 0);
        QCOMPARE(model.currentSourceId(), QString());
        QCOMPARE(model.currentContentKind(), QString());
        QCOMPARE(model.showComponentInput(), false);
        QCOMPARE(model.showLibraryImport(), false);
    }

    /**
     * @brief 验证缺少 contentKind 字段时按 library 兼容处理。
     */
    void missingContentKindDefaultsToLibrary() {
        // injected：省略 contentKind 字段的注入列表。
        const QVariantList injected = {
            QVariantMap{{QStringLiteral("id"), QStringLiteral("legacy")},
                        {QStringLiteral("displayName"), QStringLiteral("Legacy")},
                        {QStringLiteral("extensions"), QVariantList{QStringLiteral(".legacy")}}},
        };
        // model：兼容旧字段的输入目标模型。
        ImportSourceModel model;
        model.setSources(injected);
        QCOMPARE(model.availableSources().size(), 1);
        QCOMPARE(model.currentContentKind(), QStringLiteral("library"));
        QCOMPARE(model.showLibraryImport(), true);
        QCOMPARE(model.showComponentInput(), false);
    }

    /**
     * @brief 验证语言切换不改变类型判断。
     */
    void languageChangeKeepsContentKindJudgment() {
        // model：默认输入目标模型。
        ImportSourceModel model;
        QCOMPARE(model.currentSourceId(), QStringLiteral("easyeda"));
        QCOMPARE(model.showComponentInput(), true);

        // languageManager：全局语言管理器。
        EasyKiConverter::LanguageManager* languageManager = EasyKiConverter::LanguageManager::instance();
        // previousLanguage：测试前语言，结束后恢复。
        const QString previousLanguage = languageManager->currentLanguage();
        languageManager->setLanguage(QStringLiteral("en"), true);
        QCOMPARE(model.currentContentKind(), QStringLiteral("component"));
        QCOMPARE(model.showComponentInput(), true);
        QCOMPARE(model.showLibraryImport(), false);

        model.setCurrentIndex(1);
        languageManager->setLanguage(QStringLiteral("zh_CN"), true);
        QCOMPARE(model.currentContentKind(), QStringLiteral("library"));
        QCOMPARE(model.showComponentInput(), false);
        QCOMPARE(model.showLibraryImport(), true);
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
