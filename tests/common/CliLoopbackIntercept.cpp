/**
 * @file CliLoopbackIntercept.cpp
 * @brief 将 CLI 子进程的网络连接限制到测试用本机服务。
 */
#include <arpa/inet.h>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>

/**
 * @brief 禁止网络数据报，防止测试绕过本机连接拦截。
 * @param domain 套接字地址族。
 * @param type 套接字类型。
 * @param protocol 协议编号。
 * @return 套接字描述符或错误。
 */
extern "C" int socket(int domain, int type, int protocol) {
    // 实际系统套接字创建函数。
    const auto realSocket = reinterpret_cast<decltype(&socket)>(dlsym(RTLD_NEXT, "socket"));
    if ((domain == AF_INET || domain == AF_INET6) && (type & SOCK_DGRAM) == SOCK_DGRAM) {
        errno = EACCES;
        return -1;
    }
    return realSocket(domain, type, protocol);
}

/**
 * @brief 将 DNS 查询解析为本机地址，避免测试访问外部网络。
 * @param node 原始主机名。
 * @param service 原始服务名。
 * @param hints 原始解析参数。
 * @param result 接收解析结果。
 * @return 系统解析函数的返回值。
 */
extern "C" int getaddrinfo(const char* node,
                           const char* service,
                           const struct addrinfo* hints,
                           struct addrinfo** result) {
    // 解析器：实际系统解析函数。
    const auto resolver = reinterpret_cast<decltype(&getaddrinfo)>(dlsym(RTLD_NEXT, "getaddrinfo"));
    return resolver(node ? "127.0.0.1" : node, service, hints, result);
}

/**
 * @brief 将所有 IPv4 连接重定向到本机测试端口。
 * @param fd 套接字描述符。
 * @param address 原始地址。
 * @param length 原始地址长度。
 * @return 系统连接函数的返回值。
 */
extern "C" int connect(int fd, const struct sockaddr* address, socklen_t length) {
    // 连接函数：实际系统连接函数。
    const auto realConnect = reinterpret_cast<decltype(&connect)>(dlsym(RTLD_NEXT, "connect"));
    if (address && address->sa_family == AF_INET) {
        // 目标地址：使用本机测试服务替换原始地址。
        struct sockaddr_in target;
        std::memcpy(&target, address, sizeof(target));
        target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        target.sin_port = htons(static_cast<unsigned short>(std::atoi(std::getenv("EASYKI_TEST_LOOPBACK_PORT"))));
        return realConnect(fd, reinterpret_cast<const struct sockaddr*>(&target), sizeof(target));
    }
    if (address && address->sa_family == AF_INET6) {
        errno = ENETUNREACH;
        return -1;
    }
    return realConnect(fd, address, length);
}
