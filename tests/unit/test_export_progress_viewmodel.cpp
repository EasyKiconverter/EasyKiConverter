#include "services/CadDataLoader.h"
#include "services/ComponentService.h"
#include "services/export/ExportProgress.h"
#include "services/export/FootprintExportStage.h"
#include "services/export/ParallelExportService.h"
#include "tests/common/TestPaths.hpp"
#include "ui/viewmodels/ExportProgressViewModel.h"
#include "utils/logging/ErrorDiagnostic.h"
#include "utils/logging/Log.h"

#include <QJsonDocument>
#include <QMetaType>
#include <QScopeGuard>
#include <QtTest/QtTest>

namespace EasyKiConverter {

class TestExportProgressViewModel : public QObject {
    Q_OBJECT

private slots:

    /**
     * @brief 同一器件的重复失败和嵌入式模型镜像只生成一条错误记录。
     */
    void exportFailureContextIsRecordedOnce() {
        ParallelExportService service;  ///< 接收逐项失败状态的导出服务。
        ExportOptions options;  ///< 启用嵌入式模型镜像的导出选项。
        options.targetFormat = TargetEdaFormat::Altium;
        options.exportModel3D = true;
        service.setOptions(options);
        auto* logger = Logger::instance();  ///< 捕获导出服务错误的全局日志器。
        const LogLevel oldLevel = logger->globalLevel();  ///< 测试前的全局级别。
        logger->setGlobalLevel(LogLevel::Info);
        QStringList messages;  ///< 已发出的错误记录正文。
        QString context;  ///< 业务层传给错误输出器的独立任务前缀。
        QObject::connect(logger, &Logger::logRecord, &service, [&messages, &context](const LogRecord& record) {
            if (record.level == LogLevel::Error && record.module == LogModule::Export) {
                context = record.diagnostic ? record.diagnostic->summary() : QString();
                messages.append(record.message);
            }
        });
        ExportItemStatus failure;  ///< 重复上报的同一封装失败。
        failure.status = ExportItemStatus::Status::Failed;
        failure.errorMessage = QStringLiteral("write failed");
        // attempt：两次上报相同的器件失败。
        for (int attempt = 0; attempt < 2; ++attempt) {
            QVERIFY(QMetaObject::invokeMethod(&service,
                                              "onExportItemStatusChanged",
                                              Qt::DirectConnection,
                                              Q_ARG(QString, QStringLiteral("C2040")),
                                              Q_ARG(QString, QStringLiteral("Footprint")),
                                              Q_ARG(ExportItemStatus, failure)));
        }
        QCOMPARE(messages.size(), 1);
        QVERIFY(context.contains(QStringLiteral("目标=altium")));
        QVERIFY(context.contains(QStringLiteral("阶段=Footprint")));
        QVERIFY(context.contains(QStringLiteral("器件=C2040")));
        QVERIFY(messages.first().contains(QStringLiteral("write failed")));
        QCOMPARE(failure.errorMessage, messages.first());
        QVERIFY(!context.contains(failure.errorMessage));
        QVERIFY(context.contains(QStringLiteral("阶段=Footprint 器件=C2040")));
        logger->setGlobalLevel(oldLevel);
    }

    /**
     * @brief 四种嵌入式格式均按失败来源去重，独立模型错误、其他器件和重试仍需记录。
     */
    void embeddedModelFailureOrigins() {
        auto* logger = Logger::instance();  ///< 观察服务实际发出的错误记录。
        const auto level = logger->globalLevel();  ///< 测试前的日志级别。
        const auto reset = qScopeGuard([&] { logger->setGlobalLevel(level); });  ///< 在断言失败时也恢复配置。
        logger->setGlobalLevel(LogLevel::Info);
        // target：各自使用独立任务的嵌入式目标格式。
        for (const auto target :
             {TargetEdaFormat::Altium, TargetEdaFormat::Allegro, TargetEdaFormat::LibrePcb, TargetEdaFormat::Horizon}) {
            QStringList messages;  ///< 当前任务捕获的错误。
            ParallelExportService service;  ///< 当前目标的服务。
            ExportOptions options;  ///< 启用嵌入模型的配置。
            options.targetFormat = target;
            options.exportModel3D = true;
            QTemporaryDir temp;  ///< 隔离真实封装阶段的临时输出。
            QVERIFY(temp.isValid());
            options.outputPath = temp.path();
            FootprintExportStage stage;  ///< 缺少组件数据时会发布派生的模型失败。
            stage.setOptions(options);
            QSignalSpy propagated(&stage, &FootprintExportStage::embeddedModel3DStatusChanged);
            ///< 真实封装阶段发出的关联状态。
            QSignalSpy completed(&stage, &ExportTypeStage::completed);  ///< 正常完成后再回收线程，避免主动取消。
            stage.start({"C123"}, {});
            QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 5000);
            QVERIFY(stage.waitForFinished());
            QCOMPARE(propagated.count(), 1);
            const auto derived = propagated.first().at(1).value<ExportItemStatus>();  ///< 真实的模型失败来源。
            QVERIFY(derived.propagatedFromFootprint);
            service.setOptions(options);
            QSignalSpy updates(&service, &ParallelExportService::itemStatusChanged);  ///< 所有状态仍应通知界面。
            // record：服务分发的日志记录。
            connect(logger, &Logger::logRecord, &service, [&](const LogRecord& record) {
                if (record.level == LogLevel::Error && record.module == LogModule::Export)
                    messages.append(record.diagnostic ? record.diagnostic->summary() : QString());
            });
            ExportItemStatus item;  ///< 模拟封装和模型的连续状态回调。
            item.status = ExportItemStatus::Status::Failed;
            item.errorMessage = "write failed";
            // id 为器件编号，stage 为产生回调的阶段。
            const auto publish = [&](const QString& id, const QString& stage) {
                return QMetaObject::invokeMethod(&service,
                                                 "onExportItemStatusChanged",
                                                 Qt::DirectConnection,
                                                 Q_ARG(QString, id),
                                                 Q_ARG(QString, stage),
                                                 Q_ARG(ExportItemStatus, item));
            };
            QVERIFY(publish("C123", "Footprint"));
            item = derived;
            item.errorMessage = "STEP not committed";
            QVERIFY(publish("C123", "Model3D"));
            QCOMPARE(messages.size(), 1);
            QCOMPARE(updates.count(), 3);
            QCOMPARE(service.getProgress().exportTypeProgress.value("Model3D").itemStatus.value("C123").errorMessage,
                     item.errorMessage);
            item.propagatedFromFootprint = false;
            item.errorMessage = "write failed";
            QVERIFY(publish("C123", "Model3D"));
            item.errorMessage = "same failure translated";
            QVERIFY(publish("C123", "Model3D"));
            QCOMPARE(messages.size(), 2);
            QVERIFY(messages.last().contains("Model3D"));
            QVERIFY(publish("C456", "Model3D"));
            ++item.retryCount;
            QVERIFY(publish("C123", "Model3D"));
            QCOMPARE(messages.size(), 4);
            item.status = ExportItemStatus::Status::InProgress;
            QVERIFY(publish("C123", "Model3D"));
            item.status = ExportItemStatus::Status::Failed;
            item.errorMessage = "STEP parse failed";
            QVERIFY(publish("C123", "Model3D"));
            QCOMPARE(messages.size(), 5);
            QVERIFY(!messages.last().contains(item.errorMessage));
            QVERIFY(messages.last().contains(QStringLiteral("重试=1")));
        }
    }

    /**
     * @brief 验证无模型的跳过项不计为失败或进入批量失败重试。
     */
    void noModelIsNotRetriedAsFailure() {
        ParallelExportService service;  ///< 导出服务。
        ExportProgressViewModel viewModel(&service, nullptr, nullptr);  ///< 测试结果视图模型。
        const QString id = QStringLiteral("C2994781");  ///< 无模型器件编号。
        viewModel.startExport({id},
                              QStringLiteral("/tmp/easykiconverter-test"),
                              QStringLiteral("test"),
                              true,
                              true,
                              true,
                              3,
                              0,
                              false,
                              false,
                              false,
                              false,
                              false);
        ExportItemStatus success;  ///< 已完成的符号与封装状态。
        success.status = ExportItemStatus::Status::Success;
        for (const QString& type : {QStringLiteral("Symbol"), QStringLiteral("Footprint")}) {
            QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                              "handleItemStatusChanged",
                                              Qt::DirectConnection,
                                              Q_ARG(QString, id),
                                              Q_ARG(QString, type),
                                              Q_ARG(ExportItemStatus, success)));
        }
        ExportItemStatus noModel;  ///< 没有模型的跳过状态。
        noModel.status = ExportItemStatus::Status::Skipped;
        noModel.noModelAvailable = true;
        QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                          "handleItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, id),
                                          Q_ARG(QString, QStringLiteral("Model3D")),
                                          Q_ARG(ExportItemStatus, noModel)));
        QVERIFY(QMetaObject::invokeMethod(&viewModel, "flushPendingUpdates", Qt::DirectConnection));
        const QVariantMap result = viewModel.resultsList().first().toMap();  ///< 当前器件结果。
        QCOMPARE(result.value("model3DStatus").toString(), QStringLiteral("no_model"));
        QCOMPARE(result.value("status").toString(), QStringLiteral("success"));
        viewModel.retryFailedComponents();
        QCOMPARE(viewModel.resultsList().first().toMap().value("model3DStatus").toString(), QStringLiteral("no_model"));
    }

    /**
     * @brief 验证单个真实器件解析完成后展示准备状态，失败结果不会被覆盖。
     */
    void parsedComponentIsPreparedBeforeLibraryCommit() {
        const QString id = QStringLiteral("C23186");  ///< 实际样本的器件编号。
        QString error;  ///< 样本读取错误。
        const QByteArray raw = Test::TestPaths::readBytes(
            Test::TestPaths::fixturePath(QStringLiteral("easyeda/cad_basic.json")), &error);  ///< 实际 CAD 样本。
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const CadParseResult parsed = CadDataLoader::parseCadPayload(id, QJsonDocument::fromJson(raw).object());
        QVERIFY(parsed.success);
        ParallelExportService exportService;  ///< 提供预加载流程的导出服务。
        ComponentService componentService;  ///< 发布器件解析结果的服务。
        ExportProgressViewModel viewModel(&exportService, &componentService, nullptr);  ///< 导出进度视图模型。
        viewModel.startExport({id},
                              QStringLiteral("/tmp/easykiconverter-test"),
                              QStringLiteral("test"),
                              true,
                              true,
                              false,
                              0,
                              0,
                              false,
                              false,
                              false,
                              false,
                              false);
        emit componentService.cadDataReady(id, parsed.componentData);
        QVariantMap result = viewModel.resultsList().first().toMap();  ///< 当前器件结果。
        QCOMPARE(result.value("symbolStatus").toString(), QStringLiteral("prepared"));
        QCOMPARE(result.value("footprintStatus").toString(), QStringLiteral("prepared"));
        QCOMPARE(result.value("status").toString(), QStringLiteral("in_progress"));
        QVERIFY(!result.value("symbolSuccess").toBool());
        ExportItemStatus failed;  ///< 模拟库文件提交失败。
        failed.status = ExportItemStatus::Status::Failed;
        failed.errorMessage = QStringLiteral("write failed");
        QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                          "handleItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, id),
                                          Q_ARG(QString, QStringLiteral("Symbol")),
                                          Q_ARG(ExportItemStatus, failed)));
        emit componentService.cadDataReady(id, parsed.componentData);
        result = viewModel.resultsList().first().toMap();
        QCOMPARE(result.value("symbolStatus").toString(), QStringLiteral("failed"));
        QVERIFY(QMetaObject::invokeMethod(&viewModel, "handleCancelled", Qt::DirectConnection));
        result = viewModel.resultsList().first().toMap();
        QCOMPARE(result.value("footprintStatus").toString(), QStringLiteral("failed"));
    }

    /**
     * @brief 验证 initTestCase 测试场景。
     */
    void initTestCase() {
        qRegisterMetaType<ExportOverallProgress>();
        qRegisterMetaType<ExportItemStatus>();
    }

    /**
     * @brief 验证 fullReplacementTargetsNormalizeUpdateMode 测试场景。
     */
    void fullReplacementTargetsNormalizeUpdateMode() {
        // service：被测服务实例。
        ParallelExportService service;
        ExportProgressViewModel viewModel(&service, nullptr, nullptr);

        viewModel.startExport({"C2040"},
                              "/tmp/easykiconverter-test",
                              "testlib",
                              false,
                              true,
                              false,
                              0,
                              0,
                              false,
                              false,
                              false,
                              true,
                              false,
                              QString(),
                              QString(),
                              QString(),
                              static_cast<int>(TargetEdaFormat::LibrePcb));

        // options：当前测试使用的导出选项。
        const ExportOptions options = service.options();
        QVERIFY(options.overwriteExistingFiles);
        QVERIFY(!options.updateMode);
    }

    /**
     * @brief 验证 stageProgressRespectsPipelineOrdering 测试场景。
     */
    void stageProgressRespectsPipelineOrdering() {
        // service：被测服务实例。
        ParallelExportService service;
        ExportProgressViewModel viewModel(&service, nullptr, nullptr);

        viewModel.startExport({"C1", "C2", "C3", "C4"},
                              "/tmp/easykiconverter-test",
                              "testlib",
                              true,
                              true,
                              true,
                              0,
                              0,
                              true,
                              false,
                              false,
                              false,
                              false);

        // progress：测试用导出进度状态。
        ExportOverallProgress progress;
        progress.currentStage = ExportOverallProgress::Stage::Exporting;
        progress.totalComponents = 4;

        // preview：预览图导出结果。
        ExportTypeProgress preview;
        preview.typeName = QStringLiteral("PreviewImages");
        preview.totalCount = 4;
        preview.completedCount = 2;
        progress.exportTypeProgress.insert(preview.typeName, preview);

        // symbol：测试用符号数据。
        ExportTypeProgress symbol;
        symbol.typeName = QStringLiteral("Symbol");
        symbol.totalCount = 4;
        symbol.completedCount = 4;
        progress.exportTypeProgress.insert(symbol.typeName, symbol);

        // footprint：测试用封装数据。
        ExportTypeProgress footprint;
        footprint.typeName = QStringLiteral("Footprint");
        footprint.totalCount = 4;
        footprint.completedCount = 4;
        progress.exportTypeProgress.insert(footprint.typeName, footprint);

        // model3D：测试使用的配置值或状态。
        ExportTypeProgress model3D;
        model3D.typeName = QStringLiteral("Model3D");
        model3D.totalCount = 4;
        model3D.completedCount = 4;
        progress.exportTypeProgress.insert(model3D.typeName, model3D);

        // invoked：回调调用次数。
        const bool invoked = QMetaObject::invokeMethod(
            &viewModel, "handleProgressChanged", Qt::DirectConnection, Q_ARG(ExportOverallProgress, progress));
        QVERIFY(invoked);

        QCOMPARE(viewModel.fetchProgress(), 75);
        QCOMPARE(viewModel.processProgress(), 75);
        QCOMPARE(viewModel.writeProgress(), 75);
        QCOMPARE(viewModel.progress(), 75);
    }

    /**
     * @brief 验证 itemStatusesAggregateToComponentAndTypeCounts 测试场景。
     */
    void itemStatusesAggregateToComponentAndTypeCounts() {
        // service：被测服务实例。
        ParallelExportService service;
        ExportProgressViewModel viewModel(&service, nullptr, nullptr);

        viewModel.startExport({"C1", "C2"},
                              "/tmp/easykiconverter-test",
                              "testlib",
                              true,
                              true,
                              true,
                              0,
                              0,
                              false,
                              false,
                              false,
                              false,
                              false);

        auto makeStatus = [](ExportItemStatus::Status state, const QString& error = QString()) {
            // status：测试用状态对象。
            ExportItemStatus status;
            status.status = state;
            status.errorMessage = error;
            return status;
        };

        QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                          "handleItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QStringLiteral("C1")),
                                          Q_ARG(QString, QStringLiteral("Symbol")),
                                          Q_ARG(ExportItemStatus, makeStatus(ExportItemStatus::Status::Success))));
        QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                          "handleItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QStringLiteral("C1")),
                                          Q_ARG(QString, QStringLiteral("Footprint")),
                                          Q_ARG(ExportItemStatus, makeStatus(ExportItemStatus::Status::Success))));
        QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                          "handleItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QStringLiteral("C1")),
                                          Q_ARG(QString, QStringLiteral("Model3D")),
                                          Q_ARG(ExportItemStatus, makeStatus(ExportItemStatus::Status::Success))));

        QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                          "handleItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QStringLiteral("C2")),
                                          Q_ARG(QString, QStringLiteral("Symbol")),
                                          Q_ARG(ExportItemStatus, makeStatus(ExportItemStatus::Status::Success))));
        QVERIFY(QMetaObject::invokeMethod(
            &viewModel,
            "handleItemStatusChanged",
            Qt::DirectConnection,
            Q_ARG(QString, QStringLiteral("C2")),
            Q_ARG(QString, QStringLiteral("Footprint")),
            Q_ARG(ExportItemStatus, makeStatus(ExportItemStatus::Status::Failed, QStringLiteral("broken")))));
        QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                          "handleItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QStringLiteral("C2")),
                                          Q_ARG(QString, QStringLiteral("Model3D")),
                                          Q_ARG(ExportItemStatus, makeStatus(ExportItemStatus::Status::Success))));

        QVERIFY(QMetaObject::invokeMethod(&viewModel, "flushPendingUpdates", Qt::DirectConnection));

        QCOMPARE(viewModel.successCount(), 1);
        QCOMPARE(viewModel.failureCount(), 1);
        QCOMPARE(viewModel.symbolSuccessCount(), 2);
        QCOMPARE(viewModel.footprintSuccessCount(), 1);
        QCOMPARE(viewModel.model3DSuccessCount(), 2);
        QCOMPARE(viewModel.filteredPendingCount(), 0);

        // results：测试得到的实际结果数据。
        const QVariantList results = viewModel.resultsList();
        QCOMPARE(results.size(), 2);

        // first：第一个测试结果。
        const QVariantMap first = results.at(0).toMap();
        QCOMPARE(first.value("status").toString(), QStringLiteral("success"));

        // second：第二个测试结果。
        const QVariantMap second = results.at(1).toMap();
        QCOMPARE(second.value("status").toString(), QStringLiteral("failed"));
        QCOMPARE(second.value("footprintStatus").toString(), QStringLiteral("failed"));
        QCOMPARE(second.value("error").toString(), QStringLiteral("broken"));
    }

    /**
     * @brief 验证缓存来源和保留已有输出可区分且计入已完成状态。
     */
    void cachedAndReusedResultsAreComplete() {
        ParallelExportService service;  ///< 被测导出服务。
        ExportProgressViewModel viewModel(&service, nullptr, nullptr);  ///< 被测结果视图模型。
        viewModel.startExport({"C2040"},
                              "/tmp/easykiconverter-test",
                              "testlib",
                              true,
                              true,
                              true,
                              0,
                              0,
                              false,
                              false,
                              false,
                              false,
                              false);
        ExportItemStatus cached;  ///< 使用缓存源数据的成功状态。
        cached.status = ExportItemStatus::Status::Success;
        cached.usedCachedSource = true;
        ExportItemStatus reused;  ///< 保留已有模型文件的状态。
        reused.status = ExportItemStatus::Status::Skipped;
        reused.reusedOutput = true;
        for (const QString& type : {QStringLiteral("Symbol"), QStringLiteral("Footprint")}) {
            QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                              "handleItemStatusChanged",
                                              Qt::DirectConnection,
                                              Q_ARG(QString, QStringLiteral("C2040")),
                                              Q_ARG(QString, type),
                                              Q_ARG(ExportItemStatus, cached)));
        }
        QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                          "handleItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QStringLiteral("C2040")),
                                          Q_ARG(QString, QStringLiteral("Model3D")),
                                          Q_ARG(ExportItemStatus, reused)));
        QVERIFY(QMetaObject::invokeMethod(&viewModel, "flushPendingUpdates", Qt::DirectConnection));
        const QVariantMap result = viewModel.resultsList().first().toMap();  ///< 当前元器件的界面结果。
        QCOMPARE(result.value("symbolStatus").toString(), QStringLiteral("cached"));
        QCOMPARE(result.value("footprintStatus").toString(), QStringLiteral("cached"));
        QCOMPARE(result.value("model3DStatus").toString(), QStringLiteral("reused"));
        QCOMPARE(result.value("status").toString(), QStringLiteral("success"));
    }

    /**
     * @brief 验证 cancelExportMarksPendingItemsCancelledAndResetsState 测试场景。
     */
    void cancelExportMarksPendingItemsCancelledAndResetsState() {
        // service：被测服务实例。
        ParallelExportService service;
        ExportProgressViewModel viewModel(&service, nullptr, nullptr);
        QSignalSpy stoppingSpy(&viewModel, &ExportProgressViewModel::isStoppingChanged);
        QSignalSpy exportingSpy(&viewModel, &ExportProgressViewModel::isExportingChanged);

        viewModel.startExport({"C1", "C2"},
                              "/tmp/easykiconverter-test",
                              "testlib",
                              true,
                              true,
                              false,
                              0,
                              0,
                              false,
                              false,
                              false,
                              false,
                              false);

        QVERIFY(viewModel.isExporting());
        QCOMPARE(viewModel.resultsList().size(), 2);

        viewModel.cancelExport();

        QCOMPARE(viewModel.isStopping(), false);
        QCOMPARE(viewModel.isExporting(), false);
        QCOMPARE(viewModel.hasCompletedExport(), false);
        QCOMPARE(viewModel.progress(), 0);
        QCOMPARE(viewModel.status(), QStringLiteral("Export cancelled"));
        QVERIFY(stoppingSpy.count() >= 2);
        QVERIFY(exportingSpy.count() >= 2);

        // results：测试得到的实际结果数据。
        const QVariantList results = viewModel.resultsList();
        QCOMPARE(results.size(), 2);
        for (const QVariant& resultVariant : results) {
            // result：测试得到的实际结果数据。
            const QVariantMap result = resultVariant.toMap();
            QCOMPARE(result.value("status").toString(), QStringLiteral("failed"));
            QCOMPARE(result.value("symbolStatus").toString(), QStringLiteral("failed"));
            QCOMPARE(result.value("footprintStatus").toString(), QStringLiteral("failed"));
            QCOMPARE(result.value("model3DStatus").toString(), QStringLiteral("disabled"));
            QCOMPARE(result.value("error").toString(), QStringLiteral("Export cancelled"));
        }
    }

    /**
     * @brief 验证 retryFailedComponentsResetsOnlyFailedItems 测试场景。
     */
    void retryFailedComponentsResetsOnlyFailedItems() {
        // service：被测服务实例。
        ParallelExportService service;
        ExportProgressViewModel viewModel(&service, nullptr, nullptr);

        viewModel.startExport({"C1", "C2", "C3"},
                              "/tmp/easykiconverter-test",
                              "testlib",
                              true,
                              true,
                              false,
                              0,
                              0,
                              false,
                              false,
                              false,
                              false,
                              false);

        auto makeStatus = [](ExportItemStatus::Status state, const QString& error = QString()) {
            // status：测试用状态对象。
            ExportItemStatus status;
            status.status = state;
            status.errorMessage = error;
            return status;
        };

        QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                          "handleItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QStringLiteral("C1")),
                                          Q_ARG(QString, QStringLiteral("Symbol")),
                                          Q_ARG(ExportItemStatus, makeStatus(ExportItemStatus::Status::Success))));
        QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                          "handleItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QStringLiteral("C1")),
                                          Q_ARG(QString, QStringLiteral("Footprint")),
                                          Q_ARG(ExportItemStatus, makeStatus(ExportItemStatus::Status::Success))));
        QVERIFY(QMetaObject::invokeMethod(
            &viewModel,
            "handleItemStatusChanged",
            Qt::DirectConnection,
            Q_ARG(QString, QStringLiteral("C2")),
            Q_ARG(QString, QStringLiteral("Symbol")),
            Q_ARG(ExportItemStatus, makeStatus(ExportItemStatus::Status::Failed, QStringLiteral("symbol failed")))));
        QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                          "handleItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QStringLiteral("C2")),
                                          Q_ARG(QString, QStringLiteral("Footprint")),
                                          Q_ARG(ExportItemStatus, makeStatus(ExportItemStatus::Status::Success))));
        QVERIFY(QMetaObject::invokeMethod(&viewModel,
                                          "handleItemStatusChanged",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, QStringLiteral("C3")),
                                          Q_ARG(QString, QStringLiteral("Symbol")),
                                          Q_ARG(ExportItemStatus, makeStatus(ExportItemStatus::Status::Success))));
        QVERIFY(QMetaObject::invokeMethod(
            &viewModel,
            "handleItemStatusChanged",
            Qt::DirectConnection,
            Q_ARG(QString, QStringLiteral("C3")),
            Q_ARG(QString, QStringLiteral("Footprint")),
            Q_ARG(ExportItemStatus, makeStatus(ExportItemStatus::Status::Failed, QStringLiteral("footprint failed")))));
        QVERIFY(QMetaObject::invokeMethod(&viewModel, "flushPendingUpdates", Qt::DirectConnection));

        QCOMPARE(viewModel.successCount(), 1);
        QCOMPARE(viewModel.failureCount(), 2);

        viewModel.retryFailedComponents();

        QCOMPARE(viewModel.successCount(), 1);
        QCOMPARE(viewModel.failureCount(), 0);
        QCOMPARE(viewModel.filteredPendingCount(), 2);

        // results：测试得到的实际结果数据。
        const QVariantList results = viewModel.resultsList();
        QCOMPARE(results.size(), 3);

        // success：测试结果是否成功。
        const QVariantMap success = results.at(0).toMap();
        QCOMPARE(success.value("componentId").toString(), QStringLiteral("C1"));
        QCOMPARE(success.value("status").toString(), QStringLiteral("success"));
        QCOMPARE(success.value("symbolStatus").toString(), QStringLiteral("success"));
        QCOMPARE(success.value("footprintStatus").toString(), QStringLiteral("success"));

        // retrySymbol：测试用符号数据。
        const QVariantMap retrySymbol = results.at(1).toMap();
        QCOMPARE(retrySymbol.value("componentId").toString(), QStringLiteral("C2"));
        QCOMPARE(retrySymbol.value("status").toString(), QStringLiteral("pending"));
        QCOMPARE(retrySymbol.value("symbolStatus").toString(), QStringLiteral("pending"));
        QCOMPARE(retrySymbol.value("footprintStatus").toString(), QStringLiteral("pending"));
        QCOMPARE(retrySymbol.value("error").toString(), QString());

        // retryFootprint：测试用封装数据。
        const QVariantMap retryFootprint = results.at(2).toMap();
        QCOMPARE(retryFootprint.value("componentId").toString(), QStringLiteral("C3"));
        QCOMPARE(retryFootprint.value("status").toString(), QStringLiteral("pending"));
        QCOMPARE(retryFootprint.value("symbolStatus").toString(), QStringLiteral("pending"));
        QCOMPARE(retryFootprint.value("footprintStatus").toString(), QStringLiteral("pending"));
        QCOMPARE(retryFootprint.value("error").toString(), QString());
    }
};

}  // namespace EasyKiConverter

QTEST_GUILESS_MAIN(EasyKiConverter::TestExportProgressViewModel)
#include "test_export_progress_viewmodel.moc"
