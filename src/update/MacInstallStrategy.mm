/**
 * @file MacInstallStrategy.mm
 * @brief 原生框架负责签名应用包替换和系统授权，Qt 不解包或移除隔离属性。
 */
#include "MacInstallStrategy.h"

#include "services/UpdateSession.h"

#include <QPointer>
#include <QTimer>

#import <Foundation/Foundation.h>
#import <Security/Security.h>
#include <atomic>
#ifdef EASYKI_HAS_SPARKLE
#    import <Sparkle/Sparkle.h>

namespace {
std::atomic_bool verifiedHost{false};  ///< 后台完成代码身份检查前始终关闭入口。
}

/** 仅允许用户选择的目标文件，原生框架还需独立验证签名。 */
@interface EKCUpdateDelegate : NSObject <SPUUpdaterDelegate> {
@public
    EasyKiConverter::UpdateCandidate candidate;  ///< 当前会话限定的清单项。
    QPointer<EasyKiConverter::UpdateSession> session;  ///< 主窗口退出时停止授权。
}
@end

@implementation EKCUpdateDelegate

- (BOOL)updater:(SPUUpdater*)updater
    shouldProceedWithUpdate:(SUAppcastItem*)item
                updateCheck:(SPUUpdateCheck)check
                      error:(NSError**)error {
    if (session && session->mayExit() && candidate.valid(candidate.sequence) &&
        QString::fromNSString(item.fileURL.absoluteString) == candidate.asset.url.toString(QUrl::FullyEncoded) &&
        item.contentLength == static_cast<uint64_t>(candidate.asset.size))
        return YES;
    if (error)
        *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSUserCancelledError userInfo:nil];
    return NO;
}

- (BOOL)updater:(SPUUpdater*)updater
    shouldPostponeRelaunchForUpdate:(SUAppcastItem*)item
                 untilInvokingBlock:(void (^)(void))handler {
    // 会话已销毁或任务已完成时不再推迟，保证 handler 一定会被处理，避免更新重启被永久挂起。
    if (!session || session->mayExit())
        return NO;
    // 任务完成前由框架保留安装会话，不强制退出应用。
    // 定时器不挂在会话对象下，否则会话销毁会连同回调一起消失，同样导致重启被永久推迟。
    auto* poll = new QTimer;  ///< 定期检查用户任务是否完成。
    void (^resume)(void) = [handler copy];  ///< 保留框架的一次性重启回调。
    QTimer::connect(poll, &QTimer::timeout, [self, poll, resume] {
        if (!self->session || self->session->mayExit()) {  ///< 会话已销毁视为没有待保护的任务。
            poll->stop();
            poll->deleteLater();
            resume();
        }
    });
    poll->start(1000);
    return YES;
}

@end
#endif

namespace EasyKiConverter {
/**
 * @brief 在后台校验宿主、框架版本及订阅源签名要求。
 */
void prepareMacUpdater() {
#ifdef EASYKI_HAS_SPARKLE
    @autoreleasepool {
        NSBundle* host = NSBundle.mainBundle;  ///< 必须是受信任的正式签名应用，拒绝临时签名。
        NSDictionary* settings = host.infoDictionary;  ///< 只接受签名包中的固定声明。
        NSBundle* spark =
            [NSBundle bundleForClass:SPUStandardUpdaterController.class];  ///< 拒绝不支持签名订阅源的旧框架。
        NSString* release =
            [spark objectForInfoDictionaryKey:@"CFBundleShortVersionString"];  ///< 订阅源绑定从 2.11 开始。
        if (!release || [release compare:@"2.11" options:NSNumericSearch] == NSOrderedAscending ||
            ![host.bundleIdentifier isEqualToString:@"com.tangsangsimida.EasyKiConverter"] ||
            ![settings[@"SUFeedURL"]
                isEqualToString:
                    @"https://github.com/EasyKiconverter/EasyKiConverter/releases/latest/download/appcast.xml"] ||
            ![settings[@"SURequireSignedFeed"] boolValue] || ![settings[@"SURequireFeedBundleIdentifier"] boolValue] ||
            ![settings[@"SUVerifyUpdateBeforeExtraction"] boolValue] ||
            ![settings[@"SUEnableAutomaticChecks"] isEqual:@NO] || [settings[@"SUAutomaticallyUpdate"] boolValue] ||
            ![settings[@"SUPublicEDKey"] isKindOfClass:NSString.class] ||
            [[NSData alloc] initWithBase64EncodedString:settings[@"SUPublicEDKey"] options:0].length != 32)
            return;
        SecStaticCodeRef code = nullptr;  ///< 主应用完整代码签名。
        SecRequirementRef policy = nullptr;  ///< 原生 Developer ID 及公证要求。
        if (SecStaticCodeCreateWithPath((__bridge CFURLRef)host.bundleURL, kSecCSDefaultFlags, &code) ==
                errSecSuccess &&
            SecRequirementCreateWithString(
                CFSTR(
                    "anchor apple generic and certificate leaf[field.1.2.840.113635.100.6.1.13] exists and notarized"),
                kSecCSDefaultFlags,
                &policy) == errSecSuccess)
            verifiedHost =
                SecStaticCodeCheckValidity(code, kSecCSStrictValidate | kSecCSCheckNestedCode, policy) == errSecSuccess;
        if (policy)
            CFRelease(policy);
        if (code)
            CFRelease(code);
    }
#endif
}

/**
 * @brief 确认用户目标满足原生安装要求后打开更新界面。
 * @param candidate 通过清单验证的安装目标。
 * @param session 限制安装和重启时机的会话。
 * @return 框架是否接受了本次检查请求。
 */
bool openMacUpdate(const UpdateCandidate& candidate, UpdateSession* session) {
#ifdef EASYKI_HAS_SPARKLE
    if (!verifiedHost || !session || !session->mayExit() || candidate.channel != "stable" ||
        candidate.host.type != "dmg" || !candidate.valid(candidate.sequence))
        return false;
    static EKCUpdateDelegate* delegate = [EKCUpdateDelegate new];  ///< 委托生命周期覆盖框架更新检查。
    static SPUStandardUpdaterController* controller =
        [[SPUStandardUpdaterController alloc] initWithStartingUpdater:YES
                                                      updaterDelegate:delegate
                                                   userDriverDelegate:nil];  ///< 框架提供原生授权和安装界面。
    if (!controller.updater.canCheckForUpdates || controller.updater.sessionInProgress)
        return false;
    delegate->candidate = candidate;
    delegate->session = session;
    [controller checkForUpdates:nil];
    return true;
#else
    Q_UNUSED(candidate);
    Q_UNUSED(session);
    return false;
#endif
}
}  // namespace EasyKiConverter
