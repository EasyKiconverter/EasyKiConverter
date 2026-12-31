#pragma once

#include <atomic>
#include <csignal>

namespace EasyKiConverter {

/**
 * @brief 覆盖库预检及执行阶段的中断标记，仅在命令行进程中安装。
 */
class LibraryInterrupt final {
public:
    /**
     * @brief 嵌套执行入口沿用同一请求，不清除预检期间的中断。
     * @param enabled 仅处理本地库转换。
     */
    explicit LibraryInterrupt(bool enabled = true) {
        if (enabled && !s_installed) {
            requested.store(false);
            m_previous = std::signal(SIGINT, notify);
            m_owner = m_previous != SIG_ERR;
            s_installed = m_owner;
        }
    }

    /**
     * @brief 恢复调用者安装的处理器。
     */
    ~LibraryInterrupt() {
        if (m_owner) {
            std::signal(SIGINT, m_previous);
            s_installed = false;
        }
    }

    LibraryInterrupt(const LibraryInterrupt&) = delete;
    LibraryInterrupt& operator=(const LibraryInterrupt&) = delete;

    static_assert(std::atomic_bool::is_always_lock_free);
    inline static std::atomic_bool requested{false};  ///< 信号处理器与库写入线程共享的无锁标记。

private:
    /**
     * @brief 信号上下文只设置标志，不调用 Qt 或访问文件系统。
     * @param signalNumber 收到的信号。
     */
    static void notify(int signalNumber) noexcept {
        (void)signalNumber;
        requested.store(true, std::memory_order_relaxed);
    }

    inline static bool s_installed = false;  ///< 仅由 CLI 主线程管理的嵌套状态。
    bool m_owner = false;  ///< 当前作用域是否负责恢复。
    using Handler = void (*)(int);
    Handler m_previous = SIG_DFL;  ///< 入口前的处理器。
};
}  // namespace EasyKiConverter
