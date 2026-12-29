#include "AltiumSchLibImporter.h"

#include "core/altium/readers/AltiumSchLibReader.h"
#include "core/altium/utils/AltiumBinaryReader.h"
#include "core/altium/utils/AltiumCoord.h"

#include <QFileInfo>

#include <cmath>

namespace EasyKiConverter {

namespace {

/**
 * @brief 将 Altium 原始坐标转换为毫米。
 * @param raw Altium 原始坐标。
 * @return 毫米坐标。
 */
double rawToMm(int raw) {
    return raw / 10000.0 * 0.0254;
}

/**
 * @brief 大小写不敏感读取参数。
 * @param parameters 记录参数表。
 * @param key 参数键。
 * @return 参数值；不存在时返回空串。
 */
QString paramValue(const QMap<QString, QString>& parameters, const QString& key) {
    const auto it = parameters.constFind(key);  ///< 精确匹配。
    if (it != parameters.constEnd())
        return it.value();
    for (auto iter = parameters.constBegin(); iter != parameters.constEnd(); ++iter) {  // 当前参数。
        if (iter.key().compare(key, Qt::CaseInsensitive) == 0)
            return iter.value();
    }
    return QString();
}

/**
 * @brief 将单条记录转换为引脚 IR。
 * @param record Altium 记录。
 * @param diagnostics 诊断接收器。
 * @return 引脚 IR；非引脚记录返回空。
 */
IR::SymbolPinIR convertPinRecord(const AltiumSchLibReader::Record& record, Parser::ParseDiagnostics* diagnostics) {
    IR::SymbolPinIR pin;  ///< 引脚 IR。
    pin.name = paramValue(record.parameters, QStringLiteral("NAME"));
    pin.designator = paramValue(record.parameters, QStringLiteral("DESIGNATOR"));
    const QString locationX = paramValue(record.parameters, QStringLiteral("LOCATION.X"));  ///< 主体端 X。
    const QString locationY = paramValue(record.parameters, QStringLiteral("LOCATION.Y"));  ///< 主体端 Y。
    const QString lengthText = paramValue(record.parameters, QStringLiteral("PINLENGTH"));  ///< 引脚长度。
    const QString orientationText = paramValue(record.parameters, QStringLiteral("ORIENTATION"));  ///< 朝向。

    bool okX = false;  ///< X 解析是否成功。
    bool okY = false;  ///< Y 解析是否成功。
    const int rawX = locationX.toInt(&okX);  ///< 原始 X。
    const int rawY = locationY.toInt(&okY);  ///< 原始 Y。
    if (!okX || !okY) {
        if (diagnostics)
            diagnostics->add(
                Parser::ParseSeverity::Error, Parser::ParseScope::Field, QStringLiteral("Altium 引脚坐标非法"));
        return pin;
    }
    const double lengthMm = lengthText.isEmpty() ? 2.54 : rawToMm(lengthText.toInt());  ///< 引脚长度 mm。
    pin.length = lengthMm > 0.0 ? lengthMm : 2.54;
    // Altium location 为主体端；连接端沿朝向向外偏移引脚长度，与导出约定对称。
    const int orientation = orientationText.isEmpty() ? 0 : orientationText.toInt();  ///< 朝向 0=Right。
    double bodyX = rawToMm(rawX);  ///< 主体端 X mm。
    double bodyY = rawToMm(rawY);  ///< 主体端 Y mm.
    pin.direction = IR::PinDirection::Right;
    // 按 Altium 朝向把主体端从 location 回推到连接端。
    switch (orientation) {
        case 1:
            pin.direction = IR::PinDirection::Up;
            bodyY += pin.length;
            break;
        case 2:
            pin.direction = IR::PinDirection::Left;
            bodyX += pin.length;
            break;
        case 3:
            pin.direction = IR::PinDirection::Down;
            bodyY -= pin.length;
            break;
        default:
            pin.direction = IR::PinDirection::Right;
            bodyX -= pin.length;
            break;
    }
    pin.position = QPointF(bodyX, bodyY);
    return pin;
}

/**
 * @brief 将 DXP 网格整数转换为毫米。
 * @param dxp DXP 网格值（10 mil 单位）。
 * @return 毫米坐标。
 */
double dxpToMm(int dxp) {
    return dxp * 0.254;
}

/**
 * @brief 解析二进制引脚记录载荷。
 * @param payload 记录载荷（不含块标志）。
 * @param diagnostics 诊断接收器。
 * @return 引脚 IR。
 */
IR::SymbolPinIR convertBinaryPinPayload(const QByteArray& payload, Parser::ParseDiagnostics* diagnostics) {
    IR::SymbolPinIR pin;  ///< 引脚 IR。
    AltiumBinaryReader reader(payload);  ///< 二进制读取器。
    int32_t recordType = 0;  ///< 记录类型。
    uint8_t unknown = 0;  ///< 未知字节。
    int16_t ownerPartId = 0;  ///< 部件归属。
    if (!reader.readInt32(&recordType) || !reader.readUInt8(&unknown) || !reader.readInt16(&ownerPartId)) {
        if (diagnostics)
            diagnostics->add(
                Parser::ParseSeverity::Error, Parser::ParseScope::Field, QStringLiteral("Altium 二进制引脚头截断"));
        return pin;
    }
    uint8_t displayMode = 0;  ///< 显示模式。
    uint8_t innerEdge = 0;  ///< 内缘装饰。
    uint8_t outerEdge = 0;  ///< 外缘装饰。
    uint8_t inside = 0;  ///< 内部装饰。
    uint8_t outside = 0;  ///< 外部装饰。
    reader.readUInt8(&displayMode);
    reader.readUInt8(&innerEdge);
    reader.readUInt8(&outerEdge);
    reader.readUInt8(&inside);
    reader.readUInt8(&outside);
    QString description;  ///< 描述短串。
    reader.readPascalShortString(&description);
    uint8_t formalType = 0;  ///< 形式类型。
    uint8_t electricalType = 0;  ///< 电气类型。
    uint8_t conglomerate = 0;  ///< 组合标志（方向与显示位）。
    reader.readUInt8(&formalType);
    reader.readUInt8(&electricalType);
    reader.readUInt8(&conglomerate);
    int16_t lengthDxp = 0;  ///< 引脚长度 DXP。
    int16_t locationX = 0;  ///< 主体端 X DXP。
    int16_t locationY = 0;  ///< 主体端 Y DXP。
    reader.readInt16(&lengthDxp);
    reader.readInt16(&locationX);
    reader.readInt16(&locationY);
    uint32_t color = 0;  ///< 颜色。
    reader.readUInt32(&color);
    QString name;  ///< 引脚名称。
    QString designator;  ///< 引脚编号。
    reader.readPascalShortString(&name);
    reader.readPascalShortString(&designator);

    pin.name = name;
    pin.designator = designator;
    pin.length = dxpToMm(lengthDxp);
    if (pin.length <= 0.0)
        pin.length = 2.54;
    const int orientation = conglomerate & 0x03;  ///< 朝向 0=Right。
    double bodyX = dxpToMm(locationX);  ///< 主体端 X mm。
    double bodyY = dxpToMm(locationY);  ///< 主体端 Y mm。
    // 按 Altium 朝向把主体端从 location 回推到连接端。
    switch (orientation) {
        case 1:
            pin.direction = IR::PinDirection::Up;
            bodyY += pin.length;
            break;
        case 2:
            pin.direction = IR::PinDirection::Left;
            bodyX += pin.length;
            break;
        case 3:
            pin.direction = IR::PinDirection::Down;
            bodyY -= pin.length;
            break;
        default:
            pin.direction = IR::PinDirection::Right;
            bodyX -= pin.length;
            break;
    }
    pin.position = QPointF(bodyX, bodyY);
    return pin;
}

}  // namespace

/**
 * @brief 从 SchLib 文件导入符号。
 * @param filePath SchLib 文件路径。
 * @return 符号 IR 与诊断。
 */
AltiumSchLibImportResult AltiumSchLibImporter::importFile(const QString& filePath) {
    AltiumSchLibImportResult result;  ///< 导入结果。
    result.diagnostics.setFilePath(filePath);
    if (!QFileInfo::exists(filePath)) {
        result.diagnostics.add(Parser::ParseSeverity::Error,
                               Parser::ParseScope::File,
                               QStringLiteral("SchLib 文件不存在: %1").arg(filePath));
        return result;
    }

    AltiumSchLibReader reader;  ///< SchLib 读取器。
    if (!reader.open(filePath)) {
        result.diagnostics.add(Parser::ParseSeverity::Error,
                               Parser::ParseScope::File,
                               QStringLiteral("无法解析 SchLib 文件: %1").arg(filePath));
        return result;
    }
    result.recognized = true;

    const QVector<AltiumSchLibReader::ComponentInfo> components = reader.components();  ///< 组件目录。
    if (components.isEmpty()) {
        result.diagnostics.add(
            Parser::ParseSeverity::Warning, Parser::ParseScope::File, QStringLiteral("SchLib 中未找到组件"));
        return result;
    }

    for (const AltiumSchLibReader::ComponentInfo& info : components) {  // 当前组件。
        IR::SymbolComponentIR symbol;  ///< 当前符号 IR。
        symbol.name = info.name;
        symbol.partCount = info.partCount > 0 ? info.partCount : 1;
        QVector<AltiumSchLibReader::Record> records;  ///< 组件记录。
        if (!reader.readComponentRecords(info.name, &records)) {
            // 读取失败不得静默输出残缺符号；记 Error 并跳过该组件。
            result.diagnostics.add(Parser::ParseSeverity::Error,
                                   Parser::ParseScope::Symbol,
                                   QStringLiteral("Altium 组件 %1 记录读取失败，已跳过").arg(info.name),
                                   info.name);
            continue;
        }
        for (const AltiumSchLibReader::Record& record : records) {  // 当前记录。
            if (record.recordType == 2) {
                if (record.hasParameters) {
                    symbol.pins.append(convertPinRecord(record, &result.diagnostics));
                } else {
                    symbol.pins.append(convertBinaryPinPayload(record.payload, &result.diagnostics));
                }
            }
        }
        if (symbol.pins.isEmpty()) {
            result.diagnostics.add(Parser::ParseSeverity::Warning,
                                   Parser::ParseScope::Symbol,
                                   QStringLiteral("Altium 组件 %1 未解析出引脚").arg(info.name),
                                   info.name);
        }
        result.symbols.append(symbol);
    }
    return result;
}

}  // namespace EasyKiConverter
