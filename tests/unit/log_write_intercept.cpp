#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

/**
 * @brief 对指定描述符注入受控的阻塞或写入失败。
 * @param descriptor 目标文件描述符。
 * @return 需要模拟写入失败时返回 true。
 */
static bool injectFault(int descriptor) {
    const char* blockedPath = std::getenv("EASYKI_TEST_BLOCK_LOG");  ///< 需要阻塞的日志文件。
    const char* releasePath = std::getenv("EASYKI_TEST_RELEASE_FILE");  ///< 允许继续写入的标记文件。
    const char* failedPath = std::getenv("EASYKI_TEST_FAIL_LOG");  ///< 需要模拟写入失败的日志文件。
    if ((blockedPath && releasePath) || failedPath) {
        char descriptorPath[64];  ///< 文件描述符对应的 proc 路径。
        char targetPath[4096];  ///< 描述符实际指向的文件路径。
        std::snprintf(descriptorPath, sizeof(descriptorPath), "/proc/self/fd/%d", descriptor);
        const ssize_t length = readlink(descriptorPath, targetPath, sizeof(targetPath) - 1);  ///< 路径字节数。
        if (length > 0) {
            targetPath[length] = '\0';
            if (failedPath && std::strcmp(targetPath, failedPath) == 0) {
                errno = ENOSPC;
                return true;
            }
            if (blockedPath && releasePath && std::strcmp(targetPath, blockedPath) == 0) {
                const char* notifyPath = std::getenv("EASYKI_TEST_BLOCK_NOTIFY");  ///< 通知测试写入已经阻塞的标记。
                if (notifyPath) {
                    const int notify = open(notifyPath, O_CREAT | O_WRONLY, 0600);  ///< 已创建的通知文件。
                    if (notify >= 0)
                        close(notify);
                }
                const timespec interval{0, 10000000};  ///< 检查释放标记的间隔。
                while (access(releasePath, F_OK) != 0)
                    nanosleep(&interval, nullptr);
            }
        }
    }
    return false;
}

/**
 * @brief 在 Linux 子进程测试中拦截指定文件的系统写入。
 * @param descriptor 目标文件描述符。
 * @param buffer 待写入的数据。
 * @param size 待写入字节数。
 * @return 实际写入字节数或底层写入错误。
 */
extern "C" ssize_t write(int descriptor, const void* buffer, size_t size) {
    using WriteFunction = ssize_t (*)(int, const void*, size_t);  ///< 系统写入函数类型。
    static const auto realWrite = reinterpret_cast<WriteFunction>(dlsym(RTLD_NEXT, "write"));  ///< 原始写入函数。
    if (injectFault(descriptor))
        return -1;
    return realWrite(descriptor, buffer, size);
}

/**
 * @brief 在 Linux 子进程测试中拦截指定文件的标准流写入。
 * @param buffer 待写入的数据。
 * @param size 单个元素的字节数。
 * @param count 待写入元素数量。
 * @param stream 目标标准流。
 * @return 实际写入的元素数量。
 */
extern "C" size_t fwrite(const void* buffer, size_t size, size_t count, FILE* stream) {
    using WriteFunction = size_t (*)(const void*, size_t, size_t, FILE*);  ///< 标准流写入函数类型。
    static const auto realWrite = reinterpret_cast<WriteFunction>(dlsym(RTLD_NEXT, "fwrite"));  ///< 原始写入函数。
    if (injectFault(fileno(stream)))
        return 0;
    return realWrite(buffer, size, count, stream);
}

/**
 * @brief 在 Linux 测试中模拟指定历史日志的删除失败。
 * @param path 待删除文件路径。
 * @return 系统删除结果。
 */
extern "C" int unlink(const char* path) noexcept {
    using UnlinkFunction = int (*)(const char*);  ///< 系统文件删除函数类型。
    static const auto realUnlink = reinterpret_cast<UnlinkFunction>(dlsym(RTLD_NEXT, "unlink"));  ///< 原始删除函数。
    const char* failedPath = std::getenv("EASYKI_TEST_FAIL_UNLINK");  ///< 需要模拟删除失败的历史文件。
    if (failedPath && std::strcmp(path, failedPath) == 0) {
        errno = EACCES;
        return -1;
    }
    return realUnlink(path);
}

/**
 * @brief 模拟操作系统拒绝结束受阻日志子进程。
 * @param pid 目标进程编号。
 * @param signal 信号编号。
 * @return 系统调用结果。
 */
extern "C" int kill(pid_t pid, int signal) noexcept {
    using KillFunction = int (*)(pid_t, int);  ///< 系统信号函数类型。
    static const auto realKill = reinterpret_cast<KillFunction>(dlsym(RTLD_NEXT, "kill"));  ///< 原始信号函数。
    if (signal == SIGKILL && std::getenv("EASYKI_TEST_DENY_KILL")) {
        errno = EPERM;
        return -1;
    }
    return realKill(pid, signal);
}

/**
 * @brief 在 Linux GUI 故障测试中模拟 QQmlApplicationEngine::load 未创建根对象。
 * @param engine QML 引擎实例。
 * @param url 请求加载的资源地址。
 */
extern "C" void _ZN21QQmlApplicationEngine4loadERK4QUrl(void* engine, const void* url) {
    if (std::getenv("EASYKI_TEST_EMPTY_QML"))
        return;
    using LoadFunction = void (*)(void*, const void*);  ///< Qt 原始成员函数调用约定。
    static const auto load =
        reinterpret_cast<LoadFunction>(dlsym(RTLD_NEXT, "_ZN21QQmlApplicationEngine4loadERK4QUrl"));
    ///< 未注入故障时转发至 Qt 的加载入口。
    load(engine, url);
}
