#ifndef FILELOGWORKER_H
#define FILELOGWORKER_H

namespace EasyKiConverter {

/**
 * @brief 尽力配置父进程退出时自动结束内部日志进程。
 */
void configureLogWorkerParentExit();

/**
 * @brief 运行内部文件日志子进程，通过标准输入输出交换逐行 JSON 消息。
 * @return 正常关闭时返回 0，协议或输出失败时返回非零值。
 */
int runFileLogWorker();

/**
 * @brief 运行内部控制台日志子进程，另一标准流用于发送确认。
 * @param isError 是否向标准错误写入日志。
 * @return 正常关闭时返回 0，协议或输出失败时返回非零值。
 */
int runConsoleLogWorker(bool isError);

}  // namespace EasyKiConverter

#endif  // FILELOGWORKER_H
