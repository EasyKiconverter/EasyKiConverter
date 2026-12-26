/**
 * @file WindowsUpdateBridge.h
 * @brief Windows 应用与独立升级助手之间的原生交接接口。
 */
#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace EasyKiConverter::Install {

/**
 * @brief 已通过应用层检查的目标。助手仍独立执行所有可信性检查。
 */
struct Request {
    std::string transactionId;  ///< 与配置快照关联的单次安装标识。
    std::wstring package;  ///< 已下载的绝对路径。
    std::string current;  ///< 当前版本。
    std::string target;  ///< 已确认的目标版本。
    std::string channel;  ///< 发布通道。
    std::string distribution;  ///< 本机安装类型。
    std::string architecture;  ///< 编译架构。
    std::string digest;  ///< 原始制品摘要的小写十六进制值。
    std::string manifest;  ///< 发布清单原文。
    std::string signature;  ///< 独立签名原文。
    std::uint64_t size{};  ///< 制品长度。
    std::uint64_t minimumSequence{};  ///< 自动升级时的最低发布序列。
    bool explicitChoice{};  ///< 已明确确认的手动版本切换。
};

/**
 * @brief 在解析任何 GUI、CLI 或内部工作进程参数前登记本目录运行实例。
 */
bool enterApplication();

/**
 * @brief 仅当同目录没有其他独立实例时允许准备升级。
 */
bool inspectInstances();

/**
 * @brief 成功进入主窗口事件循环后通知本次启动的助手。
 */
void reportHealthy();

/**
 * @brief 读取本安装目录最近一次事务的状态，不返回敏感路径。
 * @param transactionId 可选输出，和状态取自同一条事务记录。
 */
std::string lastResult(std::string* transactionId = nullptr);

/**
 * @brief 返回当前目录对应的独立日志路径。
 */
std::wstring logPath();

/**
 * @brief 在后台清理摘要与文件名相符且未在使用的助手副本。
 */
void cleanupWorkers();

/**
 * @brief 验证 Windows 信任链、吊销状态和发布者证书指纹。
 * @param package 安装包或便携版主程序的完整路径。
 */
bool verifyPublisher(const std::wstring& package);

/**
 * @brief 未提交的交接在析构时取消，等待过程应运行于工作线程。
 */
class Handoff {
public:
    /**
     * @brief 创建独立交接上下文。
     */
    Handoff();
    /**
     * @brief 释放进程句柄，未确认的请求不能执行。
     */
    ~Handoff();
    Handoff(const Handoff&) = delete;
    Handoff& operator=(const Handoff&) = delete;

    /**
     * @brief 返回空串表示已收到就绪响应，其他值为可翻译错误代码。
     * @param request 用户确认且已匹配的制品。
     */
    std::string prepare(const Request& request);

    /**
     * @brief 仅在主程序最后一次业务检查通过后提交交接。
     */
    bool commit();

    /**
     * @brief 取消未提交的请求，允许与准备线程并发使用。
     */
    void cancel();

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;  ///< 持有本次请求的所有内核对象。
};

}  // namespace EasyKiConverter::Install
