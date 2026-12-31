// 我发现我在学校，不谈恋爱也不学习，不打游戏也不逃课，
// 每天就是处于认真听课，然后因为听不懂走神了，
// 反应过来以后再继续认真听课的循环，进入这种状态的时候，
// 我一般就是左脑和右脑已经聊美了，完全就是一个放飞自我，
// 意淫我有多少多少家产，然后怕班里有人会读心术紧急撤回一条意淫，
// 那这在恋爱小说里我不就是那种…背景板吗，
// 就每天在学校挂机任务就完成的npc
#include "Version.h"
#include "core/LanguageManager.h"
#include "core/network/NetworkClient.h"
#include "services/ComponentCacheService.h"
#include "services/ConfigService.h"
#include "services/UpdateCheckerService.h"
#include "services/export/ExportProgress.h"
#include "services/export/ParallelExportService.h"
#ifdef Q_OS_WIN
#    include "update/WindowsUpdateBridge.h"
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
#    include "update/LinuxInstallStrategy.h"
#endif
#include "services/export/TempFileManager.h"
#include "ui/viewmodels/ComponentListViewModel.h"
#include "ui/viewmodels/ExportProgressViewModel.h"
#include "ui/viewmodels/ExportSettingsViewModel.h"
#include "ui/viewmodels/ExportTargetModel.h"
#include "ui/viewmodels/ImportSourceModel.h"
#include "ui/viewmodels/LibraryImportViewModel.h"
#include "ui/viewmodels/ThemeSettingsViewModel.h"
#include "utils/CommandLineParser.h"
#include "utils/FileUtils.h"
#include "utils/cli/CliConverter.h"
#include "utils/cli/CliMachine.h"
#include "utils/cli/CompletionGenerator.h"
#include "utils/cli/LibraryInterrupt.h"
#include "utils/logging/ErrorLogAppender.h"
#include "utils/logging/FileLogWorker.h"
#include "utils/logging/Log.h"

#include <QApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QJsonDocument>
#include <QPoint>
#include <QPointer>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScreen>
#include <QSize>
#include <QStandardPaths>
#include <QSurfaceFormat>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <QWindow>

#include <cstdio>

#ifdef _WIN32
#    include <conio.h>
#    include <fcntl.h>
#    include <io.h>
#    include <windows.h>
#endif

namespace {

/**
 * @brief 在首次访问配置、缓存和日志路径前设置应用标识。
 * @param app 命令行或图形应用实例。
 */
void setApplicationIdentity(QCoreApplication& app) {
    const QString version = QString::fromLatin1(EasyKiConverter::APP_VERSION);  ///< 包含构建元数据的版本。
    const bool isNightly = version.section('+', 0, 0).contains(QStringLiteral("-dev."));  ///< 是否为夜间版。
    app.setApplicationName(isNightly ? QStringLiteral("EasyKiConverter Nightly") : QStringLiteral("EasyKiConverter"));
    app.setApplicationVersion(version);
    app.setOrganizationName(QStringLiteral("EasyKiConverter"));
    app.setOrganizationDomain(QStringLiteral("easykiconverter.com"));
}

QSharedPointer<EasyKiConverter::ErrorLogAppender> g_errorLogAppender;  ///< 默认错误日志输出器。
bool g_errorLogFailureReported = false;  ///< 是否已经报告默认错误日志失败。

/**
 * @brief 通过现有控制台诊断渠道报告默认错误文件故障。
 * @param closingFailed 关闭或刷新是否已明确失败。
 */
void reportDefaultErrorLogFailure(bool closingFailed = false) {
    if (!g_errorLogAppender || g_errorLogFailureReported)
        return;
    const QString detail = g_errorLogAppender->lastError();  ///< 最近一次异步文件错误。
    if (detail.isEmpty() && !closingFailed)
        return;
    g_errorLogFailureReported = true;
    const QString message = detail.isEmpty() ? QStringLiteral("刷新或关闭超时") : detail;  ///< 面向用户的诊断。
    EasyKiConverter::Logger::instance()->writeProgress(QStringLiteral("默认错误日志不可用: %1").arg(message));
}

/**
 * @brief 根据命令行参数和环境变量判断是否启用调试模式。
 * @param parser 调试模式配置来源。
 */
bool isDebugMode(const EasyKiConverter::CommandLineParser& parser) {
    // 优先检查命令行参数
    if (parser.isDebugMode()) {
        return true;
    }

    // 检查环境变量（向后兼容）
    if (qEnvironmentVariableIsSet("EASYKICONVERTER_DEBUG_MODE")) {
        // 调试模式环境变量值。
        QString debugValue = qEnvironmentVariable("EASYKICONVERTER_DEBUG_MODE", "false").toLower();
        return (debugValue == "true" || debugValue == "1" || debugValue == "yes");
    }
    return false;
}

/**
 * @brief 固定本次运行的显式或自动调试日志路径，供预检与初始化共用。
 * @param parser 当前命令行参数。
 * @return 无需普通文件日志时返回空路径。
 */
QString configuredLogPath(const EasyKiConverter::CommandLineParser& parser) {
    if (!parser.logFile().isEmpty() || !isDebugMode(parser))
        return parser.logFile();
    const QString directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    ///< 普通调试日志的应用数据目录。
    const QString timestamp = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");  ///< 本次运行时间。
    return QDir(directory).filePath(QStringLiteral("debug/easykiconverter_debug_%1.log").arg(timestamp));
}

/**
 * @brief 退出时优先排空可选日志，避免故障输出器重复消耗必需输出器的等待时限。
 */
void finishOptionalErrorLog() {
    if (!g_errorLogAppender || g_errorLogAppender->affectsOutcome())
        return;
    EasyKiConverter::Logger::instance()->removeAppender(g_errorLogAppender);
    if (!g_errorLogAppender->closeWithTimeout(2500))
        reportDefaultErrorLogFailure(true);
}

/**
 * @brief 解析命令行指定或便携模式使用的配置文件路径。
 * @param parser 命令行配置。
 */
QString resolveConfigFilePath(const EasyKiConverter::CommandLineParser& parser) {
    if (!parser.configFile().isEmpty()) {
        return parser.configFile();
    }
    if (parser.isPortableMode()) {
        return EasyKiConverter::ConfigService::portableConfigPath();
    }
    return QString();
}

/**
 * @brief 将命令行中的缓存目录和容量设置应用到缓存服务。
 * @param parser 命令行缓存配置。
 */
void applyCacheConfiguration(const EasyKiConverter::CommandLineParser& parser) {
    // 配置服务实例。
    auto* configService = EasyKiConverter::ConfigService::instance();
    // 缓存服务实例。
    auto* cacheService = EasyKiConverter::ComponentCacheService::instance();

    // 缓存目录路径。
    QString cacheDir = configService->getCacheDir();
    if (parser.isCacheDirSet()) {
        cacheDir = QDir::cleanPath(parser.cacheDir());
    }

    // 磁盘缓存上限（MB）。
    int diskCacheLimitMB = configService->getDiskCacheLimitMB();
    if (parser.isDiskCacheLimitSet()) {
        diskCacheLimitMB = parser.diskCacheLimitMB();
    }

    // 服务构造时已检查默认目录；仅在目标目录不同或初始化失败时重新设置。
    if (cacheService->cacheDir().isEmpty() || QDir::cleanPath(cacheService->cacheDir()) != QDir::cleanPath(cacheDir)) {
        cacheService->setCacheDir(cacheDir);
    }
    cacheService->setDiskCacheLimit(diskCacheLimitMB);
}

#ifdef _WIN32
/**
 * @brief 在 Windows 调试控制台中重新打开标准输入输出流。
 * @param stream 待重新打开的标准流。
 * @param device 目标控制台设备。
 * @param mode 文件打开模式。
 * @param streamName 标准流名称。
 */
bool reopenConsoleStream(FILE* stream, const char* device, const char* mode, const char* streamName) {
    // 是否重新打开应用。
    FILE* reopened = nullptr;
    // 启动错误信息。
    errno_t err = freopen_s(&reopened, device, mode, stream);
    if (err != 0 || reopened == nullptr) {
        qCritical() << "Failed to reopen stream" << streamName << "to" << device << "error:" << err;
        return false;
    }
    return true;
}
#endif

/**
 * @brief 初始化项目日志系统并配置平台相关的控制台输出。
 * @param debugMode 是否启用调试日志。
 * @param logLevelStr 命令行指定的日志级别。
 * @param logFilePath 日志文件路径。
 * @param syncLogging 是否启用同步日志。
 * @param stderrOnly 是否将控制台日志全部路由至标准错误流。
 * @param error 接收日志文件初始化错误。
 * @param defaultConflict 默认错误日志与当前任务路径冲突时的诊断。
 * @return 指定的日志文件成功打开或无需文件输出时返回 true。
 */
bool setupLogging(bool debugMode,
                  const QString& logLevelStr,
                  const QString& logFilePath,
                  bool syncLogging,
                  bool stderrOnly = false,
                  QString* error = nullptr,
                  const QString& defaultConflict = {}) {
    using namespace EasyKiConverter;

#ifdef _WIN32
    // 如果启用调试模式，动态分配控制台（仅对 GUI 应用有效）
    if (debugMode && !stderrOnly) {
        // 尝试分配控制台
        if (AllocConsole()) {
            // 重定向标准输出
            (void)reopenConsoleStream(stdout, "CONOUT$", "w", "stdout");
            (void)reopenConsoleStream(stderr, "CONOUT$", "w", "stderr");
            (void)reopenConsoleStream(stdin, "CONIN$", "r", "stdin");

            // 设置控制台标题
            SetConsoleTitleA("EasyKiConverter - Debug Console");

            // 启用 ANSI 转义序列支持（彩色输出）
            HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
            if (hOut != INVALID_HANDLE_VALUE) {
                // 命令行或界面运行模式。
                DWORD mode = 0;
                if (GetConsoleMode(hOut, &mode)) {
                    mode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
                    SetConsoleMode(hOut, mode);
                }
            }
        }
    }
#endif

    // 日志记录器实例。
    auto logger = Logger::instance();

    // 解析日志级别

    LogLevel logLevel = LogLevel::Info;

    if (debugMode) {
        logLevel = LogLevel::Debug;

    } else if (!logLevelStr.isEmpty()) {
        if (logLevelStr == "trace") {
            logLevel = LogLevel::Trace;

        } else if (logLevelStr == "debug") {
            logLevel = LogLevel::Debug;

        } else if (logLevelStr == "info") {
            logLevel = LogLevel::Info;

        } else if (logLevelStr == "warn") {
            logLevel = LogLevel::Warn;

        } else if (logLevelStr == "error") {
            logLevel = LogLevel::Error;

        } else if (logLevelStr == "fatal") {
            logLevel = LogLevel::Fatal;
        }
    }

    logger->setGlobalLevel(logLevel);

    // 控制台输出（彩色）
    // 默认使用异步模式（更好的性能），--sync-logging 参数可启用同步模式
    auto consoleAppender = QSharedPointer<ConsoleAppender>::create(true, !syncLogging, stderrOnly);  ///< 控制台输出器。

    consoleAppender->setFormatter(QSharedPointer<PatternFormatter>::create(PatternFormatter::simplePattern()));

    logger->addAppender(consoleAppender);

    const QString errorPath = CliMachine::defaultErrorLogPath();  ///< 默认错误日志路径。
    const bool sameFile = CliMachine::sharesErrorLog(logFilePath);  ///< 两种日志是否共用文件。
    bool explicitSuccess = true;  ///< 显式日志的初始化结果，独立于可选输出器。
    // 文件输出（仅在调试模式或明确指定日志文件路径时启用）

    if (!logFilePath.isEmpty() && !sameFile) {
        auto fileAppender = QSharedPointer<FileAppender>::create(logFilePath, 10 * 1024 * 1024, 5, !syncLogging);
        ///< 最多保留五个、每个 10 MB 的日志文件。

        if (!fileAppender->isValidPath()) {
            const QString message = fileAppender->lastError();  ///< 日志文件打开失败的诊断。
            if (error)
                *error = message;
            explicitSuccess = false;
        } else {
            fileAppender->setFormatter(QSharedPointer<PatternFormatter>::create(PatternFormatter::simplePattern()));

            logger->addAppender(fileAppender);

            LOG_INFO(LogModule::Core,
                     "日志系统已初始化 - 级别: {}, 日志文件: {}",
                     logLevelStr.isEmpty() ? "default" : logLevelStr,
                     logFilePath);
        }
    } else {
        LOG_INFO(LogModule::Core, "日志系统已初始化 - 级别: {}", logLevelStr.isEmpty() ? "default" : logLevelStr);
    }

    const QFileInfo parent(QFileInfo(errorPath).absolutePath());  ///< 只读检查明显不可用的日志目录。
    if (!defaultConflict.isEmpty()) {
        logger->writeProgress(QStringLiteral("默认错误日志已停用: %1").arg(defaultConflict));
    } else if (!sameFile && parent.exists() && !parent.isDir()) {
        QTextStream(stderr) << QStringLiteral("无法初始化默认错误日志: ") << parent.filePath() << Qt::endl;
    } else if (!errorPath.isEmpty()) {
        g_errorLogAppender = QSharedPointer<ErrorLogAppender>::create(errorPath, 10 * 1024 * 1024, 5, sameFile);
        if (g_errorLogAppender->isValidPath()) {
            logger->addAppender(g_errorLogAppender);
            auto* errorTimer = new QTimer(QCoreApplication::instance());  ///< 定期报告异步写入失败的定时器。
            QObject::connect(errorTimer, &QTimer::timeout, []() { reportDefaultErrorLogFailure(); });
            errorTimer->start(1000);
        } else {
            const QString message = g_errorLogAppender->lastError();  ///< 默认错误文件初始化失败的诊断。
            g_errorLogAppender.clear();
            if (sameFile) {
                if (error)
                    *error = message;
                explicitSuccess = false;
            } else
                QTextStream(stderr) << QStringLiteral("无法初始化默认错误日志: ") << message << Qt::endl;
        }
    } else {
        QTextStream(stderr) << QStringLiteral("无法确定默认错误日志目录") << Qt::endl;
    }

    LOG_DEBUG(LogModule::Core, "日志调试级别已启用");

    LOG_INFO(LogModule::Core, "EasyKiConverter {}", EasyKiConverter::APP_VERSION);

    // 安装 Qt 日志适配器（将 qDebug/qWarning/qCritical 重定向到新系统）
    QtLogAdapter::install();
    // 显式日志失败时仍保留默认错误日志，便于后续 QML/服务错误落盘。
    return explicitSuccess;
}

/**
 * @brief 规范化 AppImage 挂载目录或开发构建目录的路径层级。
 * @param appDir 待规范化的应用目录。
 */
QString normalizeMountedAppDir(QString appDir) {
    if (appDir.endsWith("/usr/bin")) {
        return appDir.chopped(8);  // 去掉 /usr/bin
    }
    if (appDir.endsWith("/bin")) {
        return appDir.chopped(4);  // 去掉 /bin
    }
    return appDir;
}

/**
 * @brief 根据 AppImage 环境变量或应用路径解析运行时目录。
 * @param appImagePath AppImage 文件路径。
 */
QString resolveRuntimeAppDir(const QString& appImagePath) {
    if (!appImagePath.isEmpty()) {
        return QFileInfo(appImagePath).absolutePath();
    }
    return QCoreApplication::applicationDirPath();
}

/**
 * @brief 从运行目录反推出项目根目录，供开发环境查找资源。
 * @param appDir 应用运行目录。
 */
QString resolveProjectRootFromAppDir(QString appDir) {
    appDir = normalizeMountedAppDir(std::move(appDir));
    if (appDir.endsWith("/build/bin")) {
        return appDir.chopped(10);  // 去掉 /build/bin
    }
    if (appDir.endsWith("/build")) {
        return appDir.chopped(6);  // 去掉 /build
    }
    if (appDir.endsWith("/bin")) {
        return appDir.chopped(4);  // 去掉 /bin
    }
    return appDir;
}

/**
 * @brief 按当前主题和运行环境生成任务栏图标候选路径。
 * @param darkMode 是否使用深色主题。
 */
QStringList themedTaskbarIconPaths(bool darkMode) {
    // 系统图标主题目录。
    const QString iconThemeDir = darkMode ? QStringLiteral("hicolor-dark") : QStringLiteral("hicolor");
    // 备用图标主题目录。
    const QString fallbackIconThemeDir = QStringLiteral("hicolor");
    // 主题图标对象。
    const QString themedAppIcon = darkMode ? QStringLiteral("app_icon_dark.png") : QStringLiteral("app_icon.png");
    // AppImage 文件路径。
    const QString appImagePath = qgetenv("APPIMAGE");
    // 运行时应用目录。
    const QString runtimeAppDir = resolveRuntimeAppDir(appImagePath);
    // 挂载后的应用目录。
    const QString mountedAppDir = normalizeMountedAppDir(QCoreApplication::applicationDirPath());
    // 项目根目录。
    const QString projectRoot = resolveProjectRootFromAppDir(mountedAppDir);
    // 是否运行于 AppImage。
    const bool isAppImage = !appImagePath.isEmpty();
    // 图标尺寸列表。
    const QStringList sizes = {"512x512", "256x256", "128x128", "64x64", "48x48", "32x32", "24x24", "16x16"};

    QStringList qrcIconPaths = {
        QStringLiteral(":/qt/qml/EasyKiconverter_Cpp_Version/resources/icons/") + themedAppIcon,
        QStringLiteral(":/resources/icons/") + themedAppIcon,
    };
    // AppImage 图标路径列表。
    QStringList appImageIconPaths;
    // 开发环境图标路径列表。
    QStringList devIconPaths;
    QStringList systemIconPaths = {
        QStringLiteral("io.github.tangsangsimida.easykiconverter"),
    };

    for (const QString& size : sizes) {
        // 当前图标名称。
        const QString iconName = QStringLiteral("/apps/io.github.tangsangsimida.easykiconverter.png");
        // 主题图标路径。
        const QString themedIconPath = iconThemeDir + "/" + size + iconName;
        qrcIconPaths << QStringLiteral(":/qt/qml/EasyKiconverter_Cpp_Version/resources/icons/") + themedIconPath
                     << QStringLiteral(":/resources/icons/") + themedIconPath;
        appImageIconPaths << mountedAppDir + "/usr/share/icons/" + themedIconPath
                          << runtimeAppDir + "/usr/share/icons/" + themedIconPath
                          << mountedAppDir + "/resources/icons/" + themedIconPath;
        devIconPaths << projectRoot + "/resources/icons/" + themedIconPath;
        systemIconPaths << "/usr/share/icons/" + themedIconPath;

        if (darkMode) {
            // 备用图标路径。
            const QString fallbackIconPath = fallbackIconThemeDir + "/" + size + iconName;
            qrcIconPaths << QStringLiteral(":/qt/qml/EasyKiconverter_Cpp_Version/resources/icons/") + fallbackIconPath
                         << QStringLiteral(":/resources/icons/") + fallbackIconPath;
            appImageIconPaths << mountedAppDir + "/usr/share/icons/" + fallbackIconPath
                              << runtimeAppDir + "/usr/share/icons/" + fallbackIconPath
                              << mountedAppDir + "/resources/icons/" + fallbackIconPath;
            devIconPaths << projectRoot + "/resources/icons/" + fallbackIconPath;
            systemIconPaths << "/usr/share/icons/" + fallbackIconPath;
        }
    }

    QStringList genericPaths = {
        mountedAppDir + "/" + themedAppIcon,
        runtimeAppDir + "/" + themedAppIcon,
        projectRoot + "/resources/icons/" + themedAppIcon,
        mountedAppDir + "/io.github.tangsangsimida.easykiconverter.png",
        runtimeAppDir + "/io.github.tangsangsimida.easykiconverter.png",
        projectRoot + "/io.github.tangsangsimida.easykiconverter.png",
        QStringLiteral(":/qt/qml/EasyKiconverter_Cpp_Version/resources/icons/app_icon.png"),
        QStringLiteral(":/resources/icons/app_icon.png"),
        projectRoot + "/resources/icons/app_icon.png",
    };

    // 待搜索的图标路径列表。
    QStringList iconPaths = isAppImage
                                ? appImageIconPaths + qrcIconPaths + devIconPaths + genericPaths + systemIconPaths
                                : qrcIconPaths + devIconPaths + appImageIconPaths + genericPaths + systemIconPaths;
    iconPaths.removeDuplicates();
    return iconPaths;
}

/**
 * @brief 从候选路径中加载图标并应用到应用程序和窗口。
 * @param darkMode 是否使用深色主题。
 * @param window 待设置图标的窗口。
 * @param context 日志上下文名称。
 */
bool applyTaskbarIcon(bool darkMode, QWindow* window = nullptr, const char* context = "应用程序") {
    // 待搜索的图标路径列表。
    const QStringList iconPaths = themedTaskbarIconPaths(darkMode);

    for (const QString& iconPath : iconPaths) {
        // 是否可以尝试系统图标主题。
        const bool canTryIconTheme = !iconPath.contains('/');
        if (!canTryIconTheme && !QFile::exists(iconPath)) {
            continue;
        }

        // 待使用的图标对象。
        const QIcon icon = canTryIconTheme ? QIcon::fromTheme(iconPath) : QIcon(iconPath);
        if (icon.isNull()) {
            continue;
        }

        QGuiApplication::setWindowIcon(icon);
        if (auto* application = qobject_cast<QApplication*>(QCoreApplication::instance())) {
            application->setWindowIcon(icon);
        }
        if (window) {
            window->setIcon(icon);
        }

        qDebug() << context << "任务栏图标已设置:" << iconPath << "darkMode=" << darkMode
                 << "availableSizes=" << icon.availableSizes();
        return true;
    }

    qWarning() << context << "任务栏图标设置失败，darkMode=" << darkMode << "尝试路径数:" << iconPaths.size();
    return false;
}

}  // anonymous namespace

/**
 * @brief 初始化应用程序、命令行模式和图形界面模式。
 * @param argc 命令行参数数量。
 * @param argv 命令行参数数组。
 */
int main(int argc, char* argv[]) {
#ifdef Q_OS_WIN
    // 所有进程先登记安装目录，避免安装期间启动旧的 GUI、CLI 或日志工作进程。
    if (!EasyKiConverter::Install::enterApplication())
        return 1;
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    if (argc == 3 && QByteArray(argv[1]) == QByteArrayLiteral("--internal-linux-update-worker")) {
        QCoreApplication workerApp(argc, argv);  ///< 独立的系统安装任务，不创建窗口。
        setApplicationIdentity(workerApp);
        return EasyKiConverter::runLinuxUpdateWorker(QString::fromLocal8Bit(argv[2]));
    }
#endif
    if (argc == 3 && QByteArray(argv[1]) == QByteArrayLiteral("--internal-console-writer") &&
        (QByteArray(argv[2]) == QByteArrayLiteral("stdout") || QByteArray(argv[2]) == QByteArrayLiteral("stderr")))
        return EasyKiConverter::runConsoleLogWorker(QByteArray(argv[2]) == QByteArrayLiteral("stderr"));
    if (argc == 2 && QByteArray(argv[1]) == QByteArrayLiteral("--internal-log-writer")) {
        QCoreApplication workerApp(argc, argv);  ///< 内部日志子进程的 Qt 应用对象。
        return EasyKiConverter::runFileLogWorker();
    }
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    if (!EasyKiConverter::enterLinuxApplication())
        return 1;
#endif
    // 设置 stdout 为无缓冲模式，确保日志颜色正常显示
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);

    // 在 QApplication 构造函数之前检查命令行参数
    bool showHelp = false;
    // 是否请求显示版本。
    bool showVersion = false;
    // 是否请求 CLI 模式。
    bool cliModeRequested = false;
    bool rawCliIntent = false;  ///< 参数解析失败时仍保留命令行调用意图。
    bool rawJson = false;  ///< 解析失败时保留机器可读输出意图。
    bool capabilitiesRequested = false;  ///< 是否请求查询目标能力。
    bool retryPlanRequested = false;  ///< 是否请求只读重试计划。
    for (int i = 1; i < argc; ++i) {
        // 当前命令行参数。
        QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QStringLiteral("--json") || arg.startsWith(QStringLiteral("--json=")))
            rawJson = true;
        if (arg == QStringLiteral("capabilities"))
            capabilitiesRequested = true;
        if (arg == QStringLiteral("retry-plan"))
            retryPlanRequested = true;
        if (arg.compare(QStringLiteral("convert"), Qt::CaseInsensitive) == 0 || arg == QStringLiteral("--completion") ||
            arg.startsWith(QStringLiteral("--completion=")) || arg == QStringLiteral("--complete") ||
            arg.startsWith(QStringLiteral("--complete=")) || capabilitiesRequested || retryPlanRequested || rawJson)
            rawCliIntent = true;
        // 支持 Unix 风格（-h, --help）和 Windows 风格（/h, /help, /?, ?）的参数
        if (arg == "--help" || arg == "-h" || arg == "/h" || arg == "/help" || arg == "/?" || arg == "?") {
            showHelp = true;
        } else if (arg == "--version" || arg == "-v" || arg == "/v" || arg == "/version") {
            showVersion = true;
        }
    }

    // 创建命令行参数解析器（在 QApplication 之前，以支持纯 CLI 模式）
    EasyKiConverter::CommandLineParser cmdParser(argc, argv);

    // 早期解析：检查是否为纯 CLI 模式（不需要 GUI）
    bool parsed = cmdParser.parse();
    if (parsed)
        capabilitiesRequested = cmdParser.positionalArguments().value(0) == QStringLiteral("capabilities");
    if (parsed)
        retryPlanRequested = cmdParser.positionalArguments().value(0) == QStringLiteral("retry-plan");
    // 是否处于补全模式。
    bool isCompletionMode = parsed && cmdParser.isCompletionRequested();
    // 是否处于完整补全模式。
    bool isCompleteMode = parsed && cmdParser.isCompleteRequested();
    // 是否处于 CLI 模式。
    bool isCliMode = parsed && cmdParser.isCliMode();
    // 是否为转换命令。
    bool isConvertCommand = parsed && cmdParser.hasConvertCommand();

    // 纯 CLI 模式：--completion, --complete, --help, --version, convert 子命令
    // 这些模式不需要 QApplication，只需要 QCoreApplication
    cliModeRequested =
        rawCliIntent || isCompletionMode || isCompleteMode || showHelp || showVersion || isCliMode || isConvertCommand;

    if (cliModeRequested) {
        // 纯 CLI 模式：使用 QCoreApplication
        QCoreApplication app(argc, argv);
        setApplicationIdentity(app);

        if (!parsed) {
            if (rawJson) {
                QTextStream(stdout) << QJsonDocument(
                                           EasyKiConverter::CliMachine::error(app.applicationVersion(),
                                                                              QStringLiteral("invalid_arguments"),
                                                                              cmdParser.parseError()))
                                           .toJson(QJsonDocument::Compact)
                                    << Qt::endl;
                return 2;
            }
            QTextStream err(stderr);
            err << QCoreApplication::translate("main", "错误: 无效的命令行参数") << ": " << cmdParser.parseError()
                << "\n";
            err << cmdParser.helpText();
            return 1;
        }

        if (showHelp) {
            // 帮助文本。
            QString helpText = cmdParser.helpText();
            QTextStream consoleOut(stdout);
            consoleOut << helpText;
            return 0;
        }

        if (showVersion) {
            // 版本文本。
            QString versionText = "EasyKiConverter " + app.applicationVersion() + "\n";
            QTextStream consoleOut(stdout);
            consoleOut << versionText;
            return 0;
        }

        if (!cmdParser.validate()) {
            if (rawJson) {
                QTextStream(stdout) << QJsonDocument(
                                           EasyKiConverter::CliMachine::error(app.applicationVersion(),
                                                                              QStringLiteral("invalid_arguments"),
                                                                              cmdParser.validationError()))
                                           .toJson(QJsonDocument::Compact)
                                    << Qt::endl;
                return 2;
            }
            QTextStream err(stderr);
            err << QCoreApplication::translate("main", "错误: 参数值无效") << "\n";
            err << cmdParser.validationError() << "\n\n";
            err << cmdParser.helpText();
            return 1;
        }

        if (capabilitiesRequested) {
            if (cmdParser.positionalArguments().size() != 1) {
                const QString error = QStringLiteral("能力查询不接受额外的位置参数");  ///< 无效命令诊断。
                if (rawJson)
                    QTextStream(stdout) << QJsonDocument(
                                               EasyKiConverter::CliMachine::error(app.applicationVersion(),
                                                                                  QStringLiteral("invalid_arguments"),
                                                                                  error))
                                               .toJson(QJsonDocument::Compact)
                                        << Qt::endl;
                else
                    QTextStream(stderr) << error << Qt::endl;
                return rawJson ? 2 : 1;
            }
            QTextStream(stdout) << QJsonDocument(EasyKiConverter::CliMachine::capabilities(app.applicationVersion()))
                                       .toJson(QJsonDocument::Compact)
                                << Qt::endl;
            return 0;
        }

        if (isConvertCommand && !isCliMode) {
            const QString error =
                QStringLiteral("无效的 convert 子命令；有效值: bom, component, batch");  ///< 子命令错误。
            if (rawJson)
                QTextStream(stdout) << QJsonDocument(
                                           EasyKiConverter::CliMachine::error(
                                               app.applicationVersion(), QStringLiteral("invalid_arguments"), error))
                                           .toJson(QJsonDocument::Compact)
                                    << Qt::endl;
            else
                QTextStream(stderr) << error << Qt::endl;
            return rawJson ? 2 : 1;
        }

        if (retryPlanRequested) {
            QString retryError;  ///< 报告读取或校验错误。
            const QJsonObject result = EasyKiConverter::CliMachine::retryPlan(
                cmdParser.fromReport(), app.applicationVersion(), retryError);  ///< 只读重试计划。
            QTextStream(stdout) << QJsonDocument(result).toJson(QJsonDocument::Compact) << Qt::endl;
            return retryError.isEmpty() ? 0 : 2;
        }

        if (rawJson && !isCliMode && !isCompletionMode && !isCompleteMode) {
            QTextStream(stdout) << QJsonDocument(EasyKiConverter::CliMachine::error(
                                                     app.applicationVersion(),
                                                     QStringLiteral("invalid_arguments"),
                                                     QStringLiteral("请指定 capabilities 或 convert 子命令")))
                                       .toJson(QJsonDocument::Compact)
                                << Qt::endl;
            return 2;
        }

        EasyKiConverter::LibraryInterrupt libraryInterrupt(
            cmdParser.cliMode() ==
            EasyKiConverter::CommandLineParser::CliMode::ConvertLibrary);  ///< 预检和两个库阶段共用中断处理。
        const QString logPath = configuredLogPath(cmdParser);  ///< 本次任务实际使用的普通日志路径。
        if (isCliMode) {
            QString preflightError;  ///< 本地输入和输出路径检查错误。
            QSharedPointer<const EasyKiConverter::LibraryConversionPlan> snapshot;  ///< 本地库一次性读取的快照。
            // 本地输入与输出的预检计划。
            const QJsonObject plan = EasyKiConverter::CliMachine::preflight(
                cmdParser, app.applicationVersion(), preflightError, logPath, &snapshot);  ///< 本地执行计划。
            if (!preflightError.isEmpty() || cmdParser.dryRun()) {
                if (rawJson || cmdParser.dryRun())
                    QTextStream(stdout) << QJsonDocument(plan).toJson(QJsonDocument::Compact) << Qt::endl;
                else
                    QTextStream(stderr) << preflightError << Qt::endl;
                return preflightError.isEmpty() ? 0 : (rawJson ? 2 : 1);
            }
            cmdParser.setInputPlan(plan, snapshot);
        }

        // 参数验证成功后初始化语言管理器
        if (!rawJson) {
            // 语言管理器实例。
            auto* langManager = EasyKiConverter::LanguageManager::instance();
            // CLI 使用的语言。
            QString cliLang = cmdParser.language();
            if (!cliLang.isEmpty() && (cliLang == "zh_CN" || cliLang == "en")) {
                langManager->setLanguage(cliLang, /*force=*/true);
            }
        }

        // 配置文件路径。
        const QString configFilePath = resolveConfigFilePath(cmdParser);
        EasyKiConverter::TempFileManager::recoverIncompleteTransactions();
        EasyKiConverter::ConfigService::instance()->loadConfig(configFilePath);
        applyCacheConfiguration(cmdParser);

        // 处理补全请求
        if (isCompletionMode) {
            // 命令行 Shell 名称。
            QString shell = cmdParser.completionShell();
            // 命令行 Shell 类型。
            auto shellType = EasyKiConverter::CompletionGenerator::parseShell(shell);
            QTextStream out(stdout);
            out << EasyKiConverter::CompletionGenerator::generate(shellType);
            return 0;
        }

        // 处理动态补全请求
        if (isCompleteMode) {
            // 补全类型。
            QString completeType = cmdParser.completeType();
            QTextStream out(stdout);

            if (completeType == "lcsc-id") {
                // 输出缓存中的 LCSC ID 列表
                auto* cache = EasyKiConverter::ComponentCacheService::instance();
                if (cache) {
                    // 元器件编号列表。
                    QStringList ids = cache->getCachedComponentIds();
                    for (const QString& id : ids) {
                        out << id << "\n";
                    }
                }
            }

            return 0;
        }

        // CLI 转换模式
        if (isCliMode) {
            if (cmdParser.offline())
                EasyKiConverter::NetworkClient::instance().setOffline(true);
#ifdef _WIN32
            const HANDLE outputHandle = GetStdHandle(STD_OUTPUT_HANDLE);  ///< 父进程提供的标准输出句柄。
            const HANDLE errorHandle = GetStdHandle(STD_ERROR_HANDLE);  ///< 父进程提供的标准错误句柄。
            // 父进程提供的输出句柄类型。
            const DWORD outputType = outputHandle && outputHandle != INVALID_HANDLE_VALUE
                                         ? GetFileType(outputHandle)
                                         : FILE_TYPE_UNKNOWN;  ///< 输出句柄类型。
            // 父进程提供的错误句柄类型。
            const DWORD errorType = errorHandle && errorHandle != INVALID_HANDLE_VALUE
                                        ? GetFileType(errorHandle)
                                        : FILE_TYPE_UNKNOWN;  ///< 错误句柄类型。
            const bool outputRedirected =
                outputType == FILE_TYPE_PIPE || outputType == FILE_TYPE_DISK;  ///< 标准输出是否被重定向。
            const bool errorRedirected =
                errorType == FILE_TYPE_PIPE || errorType == FILE_TYPE_DISK;  ///< 标准错误是否被重定向。
            // 尝试附加到父进程的控制台
            if (!outputRedirected && !errorRedirected && !AttachConsole(ATTACH_PARENT_PROCESS)) {
                AllocConsole();
                SetConsoleTitleA("EasyKiConverter - CLI");
            }
            if (!outputRedirected)
                (void)reopenConsoleStream(stdout, "CONOUT$", "w", "stdout");
            if (!errorRedirected)
                (void)reopenConsoleStream(stderr, "CONOUT$", "w", "stderr");
#endif
            // 初始化日志系统（CLI 模式也需要日志）
            bool debugMode = isDebugMode(cmdParser);
            QString loggingError;  ///< 显式日志文件初始化失败的诊断。
            const QString defaultConflict = EasyKiConverter::CliMachine::logPathError(
                cmdParser, EasyKiConverter::CliMachine::defaultErrorLogPath());
            ///< 默认错误文件不得与本次输入、报告或输出目录重叠。
            if (!setupLogging(debugMode,
                              cmdParser.logLevel(),
                              logPath,
                              cmdParser.isSyncLogging(),
                              rawJson,
                              &loggingError,
                              defaultConflict)) {
                if (rawJson)
                    QTextStream(stdout) << QJsonDocument(
                                               EasyKiConverter::CliMachine::error(app.applicationVersion(),
                                                                                  QStringLiteral("log_file_error"),
                                                                                  loggingError))
                                               .toJson(QJsonDocument::Compact)
                                        << Qt::endl;
                else
                    QTextStream(stderr) << loggingError << Qt::endl;
                return rawJson ? 4 : 1;
            }

            // 创建并执行 CLI 转换器
            EasyKiConverter::CliConverter cliConverter(cmdParser);
            // 操作是否成功。
            bool success = cliConverter.execute();

            if (!rawJson && !success) {
                QTextStream err(stderr);
                err << QCoreApplication::translate("main", "错误: ") << cliConverter.errorMessage() << "\n";
            }

            // 清理日志
            EasyKiConverter::QtLogAdapter::uninstall();
            // 日志记录器实例。
            auto* logger = EasyKiConverter::Logger::instance();
            bool loggingSuccess = true;  ///< 日志输出是否在时限内完成。
            if (logger) {
                finishOptionalErrorLog();
                loggingSuccess = logger->flushWithTimeout(5000);
                if (!logger->closeWithTimeout(5000))
                    loggingSuccess = false;
            }
            if (!loggingSuccess && !rawJson)
                QTextStream(stderr) << QStringLiteral("日志刷新或关闭失败，请检查输出设备") << Qt::endl;

            if (rawJson) {
                QJsonObject result = cliConverter.jsonResult();  ///< 转换结果；前置输入失败时为空。
                if (!loggingSuccess) {
                    const QJsonObject exportResult = result;  ///< 日志失败前的完整导出结果。
                    result = EasyKiConverter::CliMachine::error(app.applicationVersion(),
                                                                QStringLiteral("log_write_error"),
                                                                QStringLiteral("日志刷新或关闭失败，请检查输出设备"));
                    if (!exportResult.isEmpty())
                        result.insert(QStringLiteral("export_result"), exportResult);
                } else if (result.isEmpty())
                    result = EasyKiConverter::CliMachine::error(
                        app.applicationVersion(), QStringLiteral("export_failed"), cliConverter.errorMessage());
                QTextStream(stdout) << QJsonDocument(result).toJson(QJsonDocument::Compact) << Qt::endl;
            }

            if (rawJson && !success) {
                const QString resultStatus =
                    cliConverter.jsonResult().value(QStringLiteral("status")).toString();  ///< 机器可读结果的整体状态。
                const QString exportStatus = cliConverter.jsonResult()
                                                 .value(QStringLiteral("export_status"))
                                                 .toString(resultStatus);  ///< 报告失败前的导出状态。
                if (exportStatus == QStringLiteral("cancelled"))
                    return 130;
                if (exportStatus == QStringLiteral("timeout"))
                    return 124;
                if (!loggingSuccess)
                    return 4;
                if (resultStatus == QStringLiteral("report_failed"))
                    return 5;
                return resultStatus == QStringLiteral("partial_failure") ? 3 : 4;
            }
            if (rawJson && !loggingSuccess)
                return 4;
            return success && loggingSuccess ? 0 : 1;
        }

        // convert 命令存在但无效子命令（如 easykiconverter convert abc）
        if (isConvertCommand && !isCliMode) {
            QTextStream err(stderr);
            err << QCoreApplication::translate("main", "错误: 无效的 convert 子命令") << "\n";
            err << QCoreApplication::translate("main", "有效的子命令: bom, component, batch") << "\n\n";
            err << cmdParser.cliHelpText();
            return 1;
        }

        // 到达此处的唯一可能是 isConvertCommand 但 isCliMode=false（无效子命令）
        // 该路径已在上面返回 1，此处不会执行到此
        // 防御性断言：确保所有 CLI 模式请求都在上面正确处理
        Q_ASSERT_X(false, "main", "Unhandled CLI mode path");
        return 1;
    }

    // 渲染表面格式。
    QSurfaceFormat surfaceFormat = QSurfaceFormat::defaultFormat();
    surfaceFormat.setAlphaBufferSize(8);
    QSurfaceFormat::setDefaultFormat(surfaceFormat);
    QQuickWindow::setDefaultAlphaBuffer(true);

#ifdef _WIN32
    // Windows 透明无边框窗口在 Vulkan 后端下可能出现圆角透明区域被合成为黑色。
    // Direct3D 11 是 Qt Quick 在 Windows 上更稳定的默认路径。
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
    qInfo() << "已将 Windows 渲染后端设置为 Direct3D 11，并启用 alpha buffer";
#elif defined(Q_OS_MACOS)
    // macOS 上没有通用 Vulkan 驱动，Metal 是 Qt Quick 的原生后端。
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Metal);
    qInfo() << "已将 macOS 渲染后端设置为 Metal";
#else
    // 其他非 Windows 平台保留 Vulkan 优先策略。
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    qInfo() << "已将渲染后端优先设置为 Vulkan";
#endif

    // GUI 模式：使用完整的 QApplication
    // 设置 QML 样式为 Basic，以消除原生样式自定义警告
    QQuickStyle::setStyle("Basic");
    // High DPI 适配：使用 PassThrough 策略避免分数缩放下的模糊和舍入误差
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QApplication app(argc, argv);

    // 自动检测并记录实际生效的渲染后端
    QTimer::singleShot(0, []() {
        // 临时窗口对象。
        QQuickWindow tempWindow;
        // API 名称。
        const char* apiName = "Unknown";
        /**
 * @brief 将 Qt 图形 API 枚举转换为日志中的可读名称。
 */
        switch (tempWindow.graphicsApi()) {
            case QSGRendererInterface::Unknown:
                apiName = "Unknown";
                break;
            case QSGRendererInterface::Software:
                apiName = "Software";
                break;
            case QSGRendererInterface::OpenVG:
                apiName = "OpenVG";
                break;
            case QSGRendererInterface::OpenGL:
                apiName = "OpenGL";
                break;
            case QSGRendererInterface::Direct3D11:
                apiName = "Direct3D 11";
                break;
            case QSGRendererInterface::Vulkan:
                apiName = "Vulkan";
                break;
            case QSGRendererInterface::Metal:
                apiName = "Metal";
                break;
            case QSGRendererInterface::Null:
                apiName = "Null (headless)";
                break;
            case QSGRendererInterface::Direct3D12:
                apiName = "Direct3D 12 (DX12)";
                break;
            default:
                apiName = "Other/Unknown";
                break;
        }
        qInfo() << "当前实际运行的渲染 API:" << apiName;
    });

    // 设置应用程序信息
    setApplicationIdentity(app);

    // 注意：所有 CLI 模式处理（--help, --version, --completion, --complete, convert 子命令）
    // 已在 QCoreApplication 阶段处理完毕。如果到达此处，说明是纯 GUI 启动。
    // 命令行参数已在 CLI 路径解析并验证，无需重复解析。

    // 检查调试模式（命令行参数优先，环境变量向后兼容）
    bool debugMode = isDebugMode(cmdParser);

    // 初始化日志系统（在 QApplication 创建后立即初始化）
    QString loggingError;  ///< GUI 日志初始化失败的诊断。
    const QString logPath = configuredLogPath(cmdParser);  ///< GUI 实际使用的普通日志路径。
    const QString explicitConflict = EasyKiConverter::CliMachine::logPathError(cmdParser, logPath);
    ///< GUI 显式文件冲突时只拒绝该输出器。
    if (!explicitConflict.isEmpty())
        QTextStream(stderr) << explicitConflict << Qt::endl;
    if (!setupLogging(
            debugMode,
            cmdParser.logLevel(),
            explicitConflict.isEmpty() ? logPath : QString(),
            cmdParser.isSyncLogging(),
            false,
            &loggingError,
            EasyKiConverter::CliMachine::logPathError(cmdParser, EasyKiConverter::CliMachine::defaultErrorLogPath())))
        QTextStream(stderr) << loggingError << Qt::endl;
    EasyKiConverter::TempFileManager::recoverIncompleteTransactions();

    // 尝试设置应用程序图标（使用 QGuiApplication::setWindowIcon 确保可靠性）
    QString appImagePath = qgetenv("APPIMAGE");
    // 应用程序目录。
    QString appDir = resolveRuntimeAppDir(appImagePath);

    qDebug() << "应用目录:" << appDir;

    // 处理命令行参数 - 配置文件路径
    QString configFilePath = resolveConfigFilePath(cmdParser);
    if (!cmdParser.configFile().isEmpty()) {
        qDebug() << "使用命令行指定的配置文件:" << configFilePath;
    } else if (cmdParser.isPortableMode()) {
        qDebug() << "便携模式：配置文件保存在程序目录:" << configFilePath;
    }

    // 初始化配置服务（必须在加载图标之前，以便获取主题设置）
    EasyKiConverter::ConfigService::instance()->loadConfig(configFilePath);
    applyCacheConfiguration(cmdParser);

    // 处理命令行参数 - 调试模式设置（优先于环境变量）
    // 调试模式只通过命令行参数和环境变量控制，不会保存到配置文件
    if (cmdParser.isDebugMode()) {
        // 配置服务实例。
        auto* configService = EasyKiConverter::ConfigService::instance();
        // 设置内存中的调试模式（不保存到配置文件）
        configService->setDebugMode(true, false);
        qDebug() << "通过命令行参数启用调试模式（仅当前会话有效）";
    }

    // 处理命令行参数 - 语言设置
    if (cmdParser.isLanguageSet()) {
        // 语言管理器实例。
        auto* langManager = EasyKiConverter::LanguageManager::instance();
        // 当前语言。
        QString lang = cmdParser.language();
        if (lang == "zh_CN" || lang == "en") {
            langManager->setLanguage(lang, /*force=*/true);
            qDebug() << "通过命令行设置语言为:" << lang;
        } else {
            qWarning() << "无效的语言设置:" << lang << "，支持的选项: zh_CN, en";
        }
    } else {
        // 初始化语言管理器（使用默认语言）
        EasyKiConverter::LanguageManager::instance();
    }

    // 处理命令行参数 - 主题设置（仅在用户显式指定时应用）
    if (cmdParser.isThemeSet()) {
        // 当前主题。
        QString theme = cmdParser.theme();
        // 配置服务实例。
        auto* configService = EasyKiConverter::ConfigService::instance();
        if (theme == "dark") {
            configService->setDarkMode(true);
            qDebug() << "通过命令行设置主题为: dark";
        } else if (theme == "light") {
            configService->setDarkMode(false);
            qDebug() << "通过命令行设置主题为: light";
        } else {
            qWarning() << "无效的主题设置:" << theme << "，支持的选项: dark, light";
        }
    }

    // 加载应用图标（根据当前主题选择浅色/深色任务栏图标）。
    applyTaskbarIcon(EasyKiConverter::ConfigService::instance()->getDarkMode(), nullptr, "启动");

    // 创建 Service 实例（使用流水线架构，不设置 parent，手动管理生命周期）
    // 预先初始化缓存服务，避免首次添加组件时阻塞UI
    (void)EasyKiConverter::ComponentCacheService::instance();
    // 预先初始化统一网络客户端，避免首次请求时的冷启动抖动
    (void)EasyKiConverter::NetworkClient::instance();
    // 元器件服务实例。
    EasyKiConverter::ComponentService* componentService = new EasyKiConverter::ComponentService();
    // 导出服务实例。
    EasyKiConverter::ParallelExportService* exportService = new EasyKiConverter::ParallelExportService();
    exportService->setComponentService(componentService);

    // 注册自定义类型以支持跨线程信号槽的 QueuedConnection
    qRegisterMetaType<EasyKiConverter::ExportItemStatus>();
    qRegisterMetaType<EasyKiConverter::ExportTypeProgress>();
    qRegisterMetaType<EasyKiConverter::PreloadProgress>();
    qRegisterMetaType<EasyKiConverter::ExportOverallProgress>();

    // 创建 ViewModel 实例（不设置 parent，手动管理生命周期）
    EasyKiConverter::ComponentListViewModel* componentListViewModel =
        new EasyKiConverter::ComponentListViewModel(componentService);
    EasyKiConverter::ExportSettingsViewModel* exportSettingsViewModel =
        new EasyKiConverter::ExportSettingsViewModel(exportService);
    EasyKiConverter::ExportProgressViewModel* exportProgressViewModel =
        new EasyKiConverter::ExportProgressViewModel(exportService, componentService, componentListViewModel);
    // 主题设置视图模型。
    EasyKiConverter::ThemeSettingsViewModel* themeSettingsViewModel = new EasyKiConverter::ThemeSettingsViewModel();
    // 更新检查服务实例。
    EasyKiConverter::UpdateCheckerService* updateCheckerService = new EasyKiConverter::UpdateCheckerService();
    // 在交接安装前同步复查预加载、导出和元件验证，避免界面状态滞后。
    updateCheckerService->setInstallGuard([exportService, exportProgressViewModel, componentListViewModel]() {
        return !exportService->isRunning() && !exportProgressViewModel->isExporting() &&
               !componentListViewModel->hasPendingUpdateWork();
    });
    updateCheckerService->session()->setWorkspace(
        [componentListViewModel]() { return componentListViewModel->getAllComponentIds(); });
    // 导出目标模型。
    EasyKiConverter::ExportTargetModel* exportTargetModel = new EasyKiConverter::ExportTargetModel();
    exportTargetModel->loadPlugins(":/qt/qml/EasyKiconverter_Cpp_Version/src/resources/export_plugins.json");
    exportSettingsViewModel->setTargetModel(exportTargetModel);
    // 输入目标模型。
    EasyKiConverter::ImportSourceModel* importSourceModel = new EasyKiConverter::ImportSourceModel();
    // 库文件导入视图模型，并挂接导出管线（IR 直通）。
    EasyKiConverter::LibraryImportViewModel* libraryImportViewModel = new EasyKiConverter::LibraryImportViewModel();
    libraryImportViewModel->setExportService(exportService);
    libraryImportViewModel->setExportProgressViewModel(exportProgressViewModel);

    // 创建 QML 引擎
    auto* engine = new QQmlApplicationEngine();

    // 注册 LanguageManager 到 QML
    qmlRegisterSingletonType<QObject>(
        "EasyKiconverter_Cpp_Version", 1, 0, "LanguageManager", [](QQmlEngine*, QJSEngine*) -> QObject* {
            return EasyKiConverter::LanguageManager::instance();
        });

    // 连接语言管理器的刷新信号到引擎的重新翻译
    QObject::connect(
        EasyKiConverter::LanguageManager::instance(),
        &EasyKiConverter::LanguageManager::refreshRequired,
        engine,
        [engine]() { engine->retranslate(); },
        Qt::QueuedConnection);

    // 将 ViewModel 和 Service 注册到 QML 上下文
    engine->rootContext()->setContextProperty("componentListViewModel", componentListViewModel);
    engine->rootContext()->setContextProperty("exportSettingsViewModel", exportSettingsViewModel);
    engine->rootContext()->setContextProperty("exportProgressViewModel", exportProgressViewModel);
    engine->rootContext()->setContextProperty("themeSettingsViewModel", themeSettingsViewModel);
    engine->rootContext()->setContextProperty("updateCheckerService", updateCheckerService);
    engine->rootContext()->setContextProperty("exportTargetModel", exportTargetModel);
    engine->rootContext()->setContextProperty("importSourceModel", importSourceModel);
    engine->rootContext()->setContextProperty("libraryImportViewModel", libraryImportViewModel);
    engine->rootContext()->setContextProperty("configService", EasyKiConverter::ConfigService::instance());
    engine->rootContext()->setContextProperty("componentCacheService",
                                              EasyKiConverter::ComponentCacheService::instance());
    engine->rootContext()->setContextProperty("fileUtils", new EasyKiConverter::FileUtils(engine));

    // 连接对象创建失败信号
    QObject::connect(
        engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        [](const QUrl& url) {
            EasyKiConverter::Logger::instance()->logError(EasyKiConverter::LogModule::UI,
                                                          EasyKiConverter::ErrorDiagnostic::Event::QmlCreation,
                                                          QStringLiteral("创建QML对象失败：") + url.toString());
            QCoreApplication::exit(-1);
        },
        Qt::QueuedConnection);

    // 加载 QML 文件
    const QUrl url("qrc:/qt/qml/EasyKiconverter_Cpp_Version/src/ui/qml/Main.qml");
    engine->load(url);

    if (engine->rootObjects().isEmpty()) {
        EasyKiConverter::Logger::instance()->logError(EasyKiConverter::LogModule::UI,
                                                      EasyKiConverter::ErrorDiagnostic::Event::QmlRoot,
                                                      QStringLiteral("严重错误：QML引擎根对象加载后为空！"));
        delete engine;
        finishOptionalErrorLog();
        EasyKiConverter::Logger::instance()->flushWithTimeout(2000);
        return -1;
    }

    // 获取根窗口对象并设置窗口位置和图标
    auto* rootObject = engine->rootObjects().first();
    if (auto* window = qobject_cast<QQuickWindow*>(rootObject)) {
        auto refreshTaskbarIcon = [window]() {
            // 图标是否使用深色模式。
            const bool isDarkModeForIcon = EasyKiConverter::ConfigService::instance()->getDarkMode();
            applyTaskbarIcon(isDarkModeForIcon, window, "窗口");
        };

        refreshTaskbarIcon();

        QObject::connect(themeSettingsViewModel,
                         &EasyKiConverter::ThemeSettingsViewModel::darkModeChanged,
                         window,
                         refreshTaskbarIcon,
                         Qt::QueuedConnection);

        QPointer<QQuickWindow> guardedWindow(window);
        QTimer::singleShot(500, [guardedWindow]() {
            if (!guardedWindow)
                return;
            if (!guardedWindow->isVisible()) {
                qDebug() << "Startup fallback: window still hidden after 500ms,"
                         << "visibility=" << guardedWindow->visibility() << "position=" << guardedWindow->position()
                         << "size=" << guardedWindow->size() << "screen="
                         << (guardedWindow->screen() ? guardedWindow->screen()->name() : QStringLiteral("null"));
                guardedWindow->show();
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
                guardedWindow->raise();
                guardedWindow->requestActivate();
#endif
                QCoreApplication::processEvents();
            }

            // 窗口显示后再次设置任务栏图标
            const bool isDarkModeForIcon = EasyKiConverter::ConfigService::instance()->getDarkMode();
            applyTaskbarIcon(isDarkModeForIcon, guardedWindow.data(), "窗口显示后");
        });
    }

    // 只有主窗口成功创建且进入事件循环后才向升级助手报告健康。
    if (!engine->rootObjects().isEmpty())
        QTimer::singleShot(1500, updateCheckerService->session(), &EasyKiConverter::UpdateSession::recover);

    // 点击关闭按钮时直接退出应用程序
    app.setQuitOnLastWindowClosed(true);

    // 启动检查遵循自动检查开关和 24 小时默认间隔，设置页的手动检查会强制刷新。
    QTimer::singleShot(
        2000, updateCheckerService, [updateCheckerService]() { updateCheckerService->checkForUpdates(false); });

    // 连接应用程序的 aboutToQuit 信号，确保退出前清理所有资源
    QObject::connect(&app, &QCoreApplication::aboutToQuit, [&]() {
        qDebug() << "Application is about to quit, performing cleanup...";

        // 1. 取消导出服务（如果正在导出）
        if (exportService && exportService->isRunning()) {
            qDebug() << "Cancelling export service...";
            exportService->cancelExport();
        }

        // 2. 取消所有挂起的组件请求
        if (componentService) {
            qDebug() << "Cancelling all pending component requests...";
            componentService->cancelAllPendingRequests();
        }

        qDebug() << "Cleanup completed, application can now exit.";
    });

    // 运行事件循环
    int exitCode = app.exec();

    // === 重要：显式按顺序销毁对象，防止退出时崩溃 ===

    // 1. 清除 QML 引擎的上下文属性，防止 QML 组件访问已销毁的对象
    qDebug() << "Clearing QML context properties...";
    engine->rootContext()->setContextProperty("componentListViewModel", nullptr);
    engine->rootContext()->setContextProperty("exportSettingsViewModel", nullptr);
    engine->rootContext()->setContextProperty("exportProgressViewModel", nullptr);
    engine->rootContext()->setContextProperty("themeSettingsViewModel", nullptr);
    engine->rootContext()->setContextProperty("updateCheckerService", nullptr);
    engine->rootContext()->setContextProperty("exportTargetModel", nullptr);
    engine->rootContext()->setContextProperty("importSourceModel", nullptr);
    engine->rootContext()->setContextProperty("libraryImportViewModel", nullptr);
    engine->rootContext()->setContextProperty("componentCacheService", nullptr);

    // 2. 先销毁 QML 引擎，阻止事件继续投递到 QML/QObject 图树
    qDebug() << "Destroying QML engine...";
    delete engine;
    engine = nullptr;

    // 3. 在销毁 C++ 对象前清空挂起事件
    qDebug() << "Draining pending events before object teardown...";
    QCoreApplication::processEvents();

    // 4. 销毁 ViewModel
    qDebug() << "Destroying ViewModels...";
    delete updateCheckerService;
    updateCheckerService = nullptr;
    delete libraryImportViewModel;
    libraryImportViewModel = nullptr;
    delete importSourceModel;
    importSourceModel = nullptr;
    delete themeSettingsViewModel;
    themeSettingsViewModel = nullptr;
    delete exportProgressViewModel;
    exportProgressViewModel = nullptr;
    delete exportTargetModel;
    exportTargetModel = nullptr;
    delete exportSettingsViewModel;
    exportSettingsViewModel = nullptr;
    delete componentListViewModel;
    componentListViewModel = nullptr;

    // 5. 销毁服务（析构函数会自动调用 cancelExport 和 cleanup）
    qDebug() << "Destroying services...";
    delete exportService;
    exportService = nullptr;
    delete componentService;
    componentService = nullptr;

    qDebug() << "Destroying network client singleton...";
    EasyKiConverter::NetworkClient::destroyInstance();

    // 6. 最后清理日志
    qDebug() << "Cleaning up logging...";
    EasyKiConverter::QtLogAdapter::uninstall();
    // 日志记录器实例。
    auto* logger = EasyKiConverter::Logger::instance();
    if (logger) {
        finishOptionalErrorLog();
        logger->flush();
        logger->close();
    }

    qDebug() << "Cleanup completed, exiting...";
    return exitCode;
}
