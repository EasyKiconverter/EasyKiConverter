#pragma once

#include <QByteArray>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

namespace EasyKiConverter {

/**
 * @brief Altium 写入器共享工具
 * @details 提供 SchLib 和 PcbLib 写入器共用的工具函数。
 */
namespace AltiumWriterUtils {

/**
 * @brief 校验嵌入图片在 SchLib Storage 中使用的文件名。
 * @param name 不包含目录的文件名
 * @return 文件名是否符合 Storage 和 Windows 文件名约束
 */
inline bool isValidImageStorageName(const QString& name) {
    if (name.trimmed() != name || name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral("..") ||
        name.size() > 255)
        return false;
    if (name.contains(QChar::Null) || name.contains(QChar('\n')) || name.contains(QChar('\r')) ||
        name.contains(QChar('\t')))
        return false;
    for (const QChar ch : name) {
        if (ch.unicode() < 0x20 || QStringLiteral("<>:\"/\\|?*").contains(ch))
            return false;
    }
    if (name.endsWith(QChar(' ')) || name.endsWith(QChar('.')))
        return false;
    if (name.contains(QChar(0x200B)) || name.contains(QChar(0x200C)) || name.contains(QChar(0x200D)) ||
        name.contains(QChar(0xFEFF)))
        return false;

    QString deviceName = name;  // 去除扩展名后用于保留设备名检查的字符串。
    const qsizetype extensionStart = deviceName.indexOf(QChar('.'));  // 第一个扩展名分隔点。
    if (extensionStart >= 0)
        deviceName.truncate(extensionStart);
    static const QStringList reservedNames = {
        // Windows 保留设备名列表。
        QStringLiteral("CON"),  QStringLiteral("PRN"),  QStringLiteral("AUX"),  QStringLiteral("NUL"),
        QStringLiteral("COM1"), QStringLiteral("COM2"), QStringLiteral("COM3"), QStringLiteral("COM4"),
        QStringLiteral("COM5"), QStringLiteral("COM6"), QStringLiteral("COM7"), QStringLiteral("COM8"),
        QStringLiteral("COM9"), QStringLiteral("LPT1"), QStringLiteral("LPT2"), QStringLiteral("LPT3"),
        QStringLiteral("LPT4"), QStringLiteral("LPT5"), QStringLiteral("LPT6"), QStringLiteral("LPT7"),
        QStringLiteral("LPT8"), QStringLiteral("LPT9")};
    if (reservedNames.contains(deviceName.trimmed(), Qt::CaseInsensitive))
        return false;

    const QByteArray encodedName = name.toLocal8Bit();  // 当前平台本地编码后的文件名。
    return encodedName.size() <= 255 && QString::fromLocal8Bit(encodedName) == name;
}

/**
 * @brief 为嵌入的 3D 模型名补齐文件扩展名。
 * @param name 不含目录的模型名。
 * @return 缺少 STEP 扩展名时追加 `.step` 后的名称。
 * @details Altium Model Server 按嵌入模型名的扩展名分发解析器；缺少扩展名的
 *          STEP 记录会让 TKLCAF.dll 崩溃（访问违例），三维模型不再渲染。
 *          元件名常含小数点（如 BD2.5-D1.5），故只按尾部扩展名判断。
 */
inline QString ensureStepExtension(const QString& name) {
    const QString trimmed = name.trimmed();  // 去除首尾空白后的模型名。
    if (trimmed.isEmpty())
        return trimmed;
    if (trimmed.endsWith(QStringLiteral(".step"), Qt::CaseInsensitive) ||
        trimmed.endsWith(QStringLiteral(".stp"), Qt::CaseInsensitive))
        return trimmed;
    return trimmed + QStringLiteral(".step");
}

/**
 * @brief 获取元件的 Section Key（OLE 存储键）
 * @param name 元件名称
 * @return 符合 CFB 31 字符限制的安全键名
 *
 * @details Altium OLE 复合文档中，每个元件存储在以 SectionKey 命名的存储区中。
 *          本项目在 IR 名称与物理 storage 名称之间建立显式映射：保留常用可读字符，
 *          其余字符归一化，并由 makeUniqueSectionKeys() 按 CFB 的大小写规则消除冲突。
 *
 * @code
 * QString key = getSectionKey("Resistor/0402");
 * // key = "Resistor_0402"
 * @endcode
 */
inline QString getSectionKey(const QString& name) {
    QString key;  // 生成中的 OLE 存储键。
    const QString trimmed = name.trimmed();  // 去除首尾空白后的元件名称。
    for (const QChar ch : trimmed) {
        if (key.size() >= 31) {
            break;
        }
        const bool asciiAlphaNumeric = ch.unicode() < 128 && ch.isLetterOrNumber();  // 是否为可保留的 ASCII 字符。
        key += asciiAlphaNumeric || ch == '_' || ch == '-' || ch == '.' ? ch : QChar('_');
    }
    if (key.isEmpty()) {
        key = "_";
    }
    return key;
}

/**
 * @brief 为一组库条目生成互不冲突的 CFB storage 名称
 * @param names 原始库条目名称列表
 * @param reservedKeys 已被占用的存储键；生成的键避开这些键（大小写折叠比较）。
 * @details CFB 名称比较不区分大小写；截断后的冲突通过 _2、_3 后缀消解。
 *          追加写入已有库时使用 reservedKeys 保留既有组件的存储键。
 */
inline QStringList makeUniqueSectionKeys(const QStringList& names, const QStringList& reservedKeys) {
    QStringList result;  // 生成后的唯一存储键列表。
    QSet<QString> used;  // 已使用的大小写折叠键集合。
    for (const QString& reserved : reservedKeys)
        used.insert(reserved.toCaseFolded());
    for (const QString& name : names) {
        const QString base = getSectionKey(name);  // 当前名称的基础存储键。
        QString candidate = base;  // 当前尝试使用的存储键。
        int suffixNumber = 2;  // 冲突后缀起始编号。
        while (used.contains(candidate.toCaseFolded())) {
            const QString suffix = QString("_%1").arg(suffixNumber++);  // 当前冲突后缀。
            candidate = base.left(qMax(1, 31 - suffix.size())) + suffix;
        }
        used.insert(candidate.toCaseFolded());
        result.append(candidate);
    }
    return result;
}

/**
 * @brief 为一组库条目生成互不冲突的 CFB storage 名称
 * @param names 原始库条目名称列表
 * @details CFB 名称比较不区分大小写；截断后的冲突通过 _2、_3 后缀消解。
 */
inline QStringList makeUniqueSectionKeys(const QStringList& names) {
    return makeUniqueSectionKeys(names, QStringList());
}

/**
 * @brief 按名称读取参数表中的值，名称匹配不区分大小写
 * @details Altium 实际保存的 SchLib FileHeader 字段大小写混用（如 CompCount、LibRef0），
 *          与本写入器的全大写拼写不同；精确匹配失败时按大小写折叠回退查找。
 *          读取与追加合并共用，保证两种拼写的库都能解析并按原拼写回写。
 * @param parameters 参数键值表
 * @param name 参数名称
 * @return 参数值；不存在时返回空字符串
 */
inline QString parameterValueIgnoreCase(const QMap<QString, QString>& parameters, const QString& name) {
    const auto exact = parameters.constFind(name);  // 精确匹配的键值对。
    if (exact != parameters.constEnd())
        return exact.value();
    for (auto it = parameters.constBegin(); it != parameters.constEnd(); ++it) {
        if (it.key().compare(name, Qt::CaseInsensitive) == 0)
            return it.value();
    }
    return QString();
}

/**
 * @brief 判断参数表中是否存在指定名称的键，名称匹配不区分大小写
 * @param parameters 参数键值表
 * @param name 参数名称
 * @return 存在对应键时返回 true
 */
inline bool parameterExistsIgnoreCase(const QMap<QString, QString>& parameters, const QString& name) {
    if (parameters.contains(name))
        return true;
    for (auto it = parameters.constBegin(); it != parameters.constEnd(); ++it) {
        if (it.key().compare(name, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

/**
 * @brief 按名称读取整数参数，名称匹配不区分大小写
 * @param parameters 参数键值表
 * @param name 参数名称
 * @param fallback 参数缺失或无效时的回退值
 * @return 参数值或回退值
 */
inline int parameterIntIgnoreCase(const QMap<QString, QString>& parameters, const QString& name, int fallback) {
    bool ok = false;  // 参数转换是否成功。
    const int value = parameterValueIgnoreCase(parameters, name).toInt(&ok);  // 转换后的整数值。
    return ok ? value : fallback;
}

/**
 * @brief 计算 Altium 3D 模型校验和（未压缩 STEP 载荷的位置加权字节和，模 2^32）。
 * @param stepPayload 未压缩的 STEP 字节。
 * @return 32 位校验和。
 * @details 与 Altium 3D 引擎一致：字节 i 的权重为 i==0 ? 1 : i。
 */
inline uint32_t stepModelChecksum(const QByteArray& stepPayload) {
    uint32_t checksum = 0;  // 累加校验和。
    for (int i = 0; i < stepPayload.size(); ++i) {
        const uint32_t weight = (i == 0) ? 1u : static_cast<uint32_t>(i);  // 位置权重。
        checksum += static_cast<uint8_t>(stepPayload.at(i)) * weight;
    }
    return checksum;
}

/**
 * @brief 把文本折算为 Altium 短字符串要求的 Latin-1 编码。
 * @details 常见 Unicode 变体（⁺ ⁻ − 全角符号、希腊 μ 等）折算回 ASCII/Latin-1；
 *          其余无法编码的字符替换为 ?。SchLib 与 PcbLib 导出共用，保证同一元件
 *          的符号名与封装名折算结果一致（Altium 按名称匹配两者）。
 * @param value 原始文本。
 * @return Latin-1 安全的文本。
 */
inline QString toAltiumLatin1(const QString& value) {
    QString folded;
    folded.reserve(value.size());
    for (const QChar c : value) {
        // 优先映射常见工程符号，再处理其余字符。
        switch (c.unicode()) {
            case 0x207A:
                folded += QLatin1String("+");  // 上标加号。
                break;
            case 0x207B:
                folded += QLatin1String("-");  // 上标减号。
                break;
            case 0x2212:
            case 0x2013:
            case 0x2014:
                folded += QLatin1String("-");  // 各类长破折号 → ASCII 连字符。
                break;
            case 0xFF0B:
                folded += QLatin1String("+");  // 全角加号。
                break;
            case 0xFF0D:
                folded += QLatin1String("-");  // 全角减号。
                break;
            case 0x03BC:
                folded += QChar(0x00B5);  // 希腊 μ → Latin-1 微符号 µ。
                break;
            case 0x2103:
                folded += QString::fromLatin1("°C");  // ℃ → Latin-1 度符号 + C。
                break;
            case 0x03A9:
            case 0x2126:
                folded += QLatin1String("Ohm");  // 希腊 Ω 与 Ohm 符号 → ASCII Ohm。
                break;
            default:
                folded += c;
                break;
        }
    }
    return QString::fromLatin1(folded.toLatin1());
}

/**
 * @brief 将封装名编码为 Altium IDENTIFIER 字段（ASCII 码点逗号列表）。
 * @param name 封装名称。
 * @return 形如 "67,48,52,48,50" 的码点列表；空名返回空串。
 */
inline QString bodyIdentifierCodes(const QString& name) {
    QString encoded;  // 码点列表。
    for (int i = 0; i < name.size(); ++i) {
        if (i > 0)
            encoded += ",";
        encoded += QString::number(static_cast<int>(name.at(i).unicode()));
    }
    return encoded;
}

}  // namespace AltiumWriterUtils
}  // namespace EasyKiConverter
