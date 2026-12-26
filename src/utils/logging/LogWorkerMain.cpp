#include "FileLogWorker.h"

#ifdef _WIN32
#    include "update/WindowsUpdateBridge.h"
#endif

#include <QByteArray>
#include <QCoreApplication>

/**
 * @brief 执行独立控制台程序中的内部日志写入协议。
 * @param argc 命令行参数数量。
 * @param argv 命令行参数数组。
 * @return 日志工作进程的退出状态。
 */
int main(int argc, char* argv[]) {
#ifdef _WIN32
    // 独立日志进程同样占用安装目录中的程序文件。
    if (!EasyKiConverter::Install::enterApplication())
        return 1;
#endif
    if (argc == 3 && QByteArray(argv[1]) == QByteArrayLiteral("--internal-console-writer") &&
        (QByteArray(argv[2]) == QByteArrayLiteral("stdout") || QByteArray(argv[2]) == QByteArrayLiteral("stderr")))
        return EasyKiConverter::runConsoleLogWorker(QByteArray(argv[2]) == QByteArrayLiteral("stderr"));
    if (argc == 2 && QByteArray(argv[1]) == QByteArrayLiteral("--internal-log-writer")) {
        QCoreApplication app(argc, argv);  ///< 文件日志工作进程的 Qt 应用对象。
        return EasyKiConverter::runFileLogWorker();
    }
    return 2;
}
