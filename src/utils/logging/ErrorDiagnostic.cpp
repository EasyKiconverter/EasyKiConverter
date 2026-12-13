#include "ErrorDiagnostic.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QStringList>

namespace EasyKiConverter {

/**
 * @brief 提取多个业务来源共用的受控信息。
 * @param stage 业务阶段。
 * @param component 元器件编号。
 */
void ErrorDiagnostic::setContext(const QString& stage, const QString& component) {
    static const QRegularExpression idPattern{QStringLiteral("\\AC[0-9]{1,16}\\z")};  ///< LCSC 数字编号。
    // versionPattern：构建系统已验证日期，日志仅接受发行、候选、夜间版本及其构建元数据。
    static const QRegularExpression versionPattern{
        QStringLiteral(R"(\A[0-9]+\.[0-9]+(?:\.[0-9]+(?:-(?:beta|rc)\.[1-9][0-9]*)?|-rc[1-9][0-9]*)"
                       R"(|-dev\.[0-9]{8}(?:\.[1-9][0-9]*)?)?(?:\+[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*)?\z)")};
    const QString version = QCoreApplication::applicationVersion();  ///< GUI 或 CLI 启动时设置的版本。
    if (version.size() <= 128 && versionPattern.match(version).hasMatch())
        m_version = version;
    if (component.size() <= 17 && idPattern.match(component).hasMatch())
        m_component = component;
    static const QStringList stages{
        "preload", "export-start", "Symbol", "Footprint", "Model3D", "PreviewImages", "Datasheet"};
    ///< 仅接受服务注册的阶段，不持久化外部字符串。
    if (stage.size() <= 16 && stages.contains(stage))
        m_stage = stage;
}

/**
 * @brief 只从内部事件生成原因，路径及异常原文不能进入快照。
 * @param event 内部故障类别。
 * @param stage 写入阶段。
 * @param component 元器件编号。
 */
ErrorDiagnostic::ErrorDiagnostic(Event event, const QString& stage, const QString& component) {
    setContext(stage, component);
    // 事件对应的原因由项目统一维护。
    switch (event) {
        case Event::CacheRestore:
            m_reason = QStringLiteral("缓存元数据恢复失败");
            break;
        case Event::CacheRollback:
            m_reason = QStringLiteral("缓存迁移回滚失败");
            break;
        case Event::QmlCreation:
            m_reason = QStringLiteral("QML 对象创建失败");
            break;
        case Event::QmlRoot:
            m_reason = QStringLiteral("QML引擎根对象加载后为空");
            break;
        case Event::TrayIcon:
            m_reason = QStringLiteral("托盘图标加载失败");
            break;
        case Event::WriteException:
            m_reason = QStringLiteral("写入文件时发生异常");
            break;
        case Event::Allocation:
            m_reason = QStringLiteral("写入文件时内存不足");
            break;
        case Event::DeleteLimit:
            m_reason = QStringLiteral("递归删除数量超限");
            break;
        case Event::ServiceInit:
            m_reason = QStringLiteral("元件服务初始化失败");
            break;
    }
}

/**
 * @brief 拼接经过验证的字段，缺失值不输出。
 */
QString ErrorDiagnostic::summary() const {
    QStringList fields;  ///< 按定位顺序组织可读诊断。
    if (!m_task.isNull())
        fields << "任务=" + m_task.toString(QUuid::WithoutBraces);
    if (!m_version.isEmpty())
        fields << "版本=" + m_version;
    if (!m_target.isEmpty())
        fields << "目标=" + m_target;
    if (!m_stage.isEmpty())
        fields << "阶段=" + m_stage;
    if (!m_component.isEmpty())
        fields << "器件=" + m_component;
    if (m_retryRun > 0)
        fields << "重试轮次=" + QString::number(m_retryRun);
    if (m_retry >= 0)
        fields << "重试=" + QString::number(m_retry);
    if (m_http)
        fields << "HTTP=" + QString::number(m_http);
    if (!m_errorType.isEmpty())
        fields << "错误类型=" + m_errorType << "已取消=" + QString::number(m_cancelled);
    if (m_networkRetry >= 0)
        fields << "网络重试=" + QString::number(m_networkRetry);
    fields << "原因=" + m_reason;
    return fields.join(' ');
}

}  // namespace EasyKiConverter
