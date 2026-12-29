#include "AltiumSchLibImporter.h"

#include "AltiumSchGraphicImporter.h"
#include "core/altium/readers/AltiumSchLibReader.h"
#include "core/altium/utils/AltiumBinaryReader.h"
#include "core/altium/utils/AltiumConstants.h"

#include <QFileInfo>

#include <optional>

namespace EasyKiConverter {

namespace {

/**
 * @brief 按朝向从 Altium 主体端求 IR 外部连接端，两个坐标系均向上为正。
 * @param pin 保存方向、长度和连接点的引脚。
 * @param body 主体端毫米坐标。
 * @param length 引脚毫米长度。
 * @param orientation 原生方向编号。
 */
void setPinGeometry(IR::SymbolPinIR& pin, const QPointF& body, double length, int orientation) {
    pin.length = length;
    pin.position = body;
    // 沿外向轴移动一个引脚长度，抵消写入时的反向平移。
    switch (orientation) {
        case 0:
            pin.direction = IR::PinDirection::Right;
            pin.position.rx() += length;
            break;
        case 1:
            pin.direction = IR::PinDirection::Up;
            pin.position.ry() += length;
            break;
        case 2:
            pin.direction = IR::PinDirection::Left;
            pin.position.rx() -= length;
            break;
        case 3:
            pin.direction = IR::PinDirection::Down;
            pin.position.ry() -= length;
            break;
    }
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
 * @brief 将原生引脚属性还原到 IR，导出时再独立应用用户的电气类型策略。
 * @param pin 接收属性的引脚。
 * @param electrical 电气编码。
 * @param flags 方向与显示位。
 * @param innerEdge 内缘装饰。
 * @param outerEdge 外缘装饰。
 * @param inside 内部装饰。
 * @param outside 外部装饰。
 * @param diagnostics 未知字段和组合装饰诊断。
 */
void setPinAttributes(IR::SymbolPinIR& pin,
                      int electrical,
                      int flags,
                      int innerEdge,
                      int outerEdge,
                      int inside,
                      int outside,
                      Parser::ParseDiagnostics* diagnostics) {
    using Type = IR::PinElectricalType;
    static constexpr Type types[]{Type::Input,
                                  Type::Bidirectional,
                                  Type::Output,
                                  Type::OpenCollector,
                                  Type::Passive,
                                  Type::TriState,
                                  Type::OpenEmitter,
                                  Type::Power};  ///< 原生编码从零开始。
    if (electrical >= 0 && electrical < 8)
        pin.electricalType = types[electrical];
    else
        diagnostics->add(Parser::ParseSeverity::Warning,
                         Parser::ParseScope::Field,
                         QStringLiteral("Altium 未知引脚电气类型 %1").arg(electrical),
                         pin.designator);
    pin.display.isVisible = !(flags & AltiumConstants::SCH_PIN_HIDDEN);
    pin.showName = pin.display.showName = (flags & AltiumConstants::SCH_PIN_SHOW_NAME) != 0;
    pin.showDesignator = pin.display.showDesignator = (flags & AltiumConstants::SCH_PIN_SHOW_DESIGNATOR) != 0;
    pin.hasClock = pin.style.clock = innerEdge == 3;
    pin.hasDot = pin.style.inverted = outerEdge == 1;
    pin.style.activeLow = outerEdge == 4;
    static const QMap<int, IR::PinDecoration> insideMap{
        {9, IR::PinDecoration::OpenCollector},
        {23, IR::PinDecoration::OpenEmitter},
        {10, IR::PinDecoration::HiZ},
        {12, IR::PinDecoration::Pulse},
        {8, IR::PinDecoration::Postponed},
        {30, IR::PinDecoration::ShiftLeft},
        {7, IR::PinDecoration::ShiftRight},
        {11, IR::PinDecoration::HighCurrent},
        {13, IR::PinDecoration::Schmitt},
        {14, IR::PinDecoration::Delay},
        {22, IR::PinDecoration::OpenCollectorPullUp},
        {24, IR::PinDecoration::OpenEmitterPullUp},
        {32, IR::PinDecoration::OpenCircuitOutput}};  ///< 原生内部装饰编码。
    static const QMap<int, IR::PinDecoration> outsideMap{
        {5, IR::PinDecoration::AnalogInput},
        {6, IR::PinDecoration::NoConnect},
        {15, IR::PinDecoration::GroupLine},
        {33, IR::PinDecoration::FlagRight},
        {2, IR::PinDecoration::FlagLeft},
        {25, IR::PinDecoration::DigitalInput},
        {16, IR::PinDecoration::GroupBinary},
        {31, IR::PinDecoration::InputOutput},
        {18, IR::PinDecoration::Pi},
        {19, IR::PinDecoration::GreaterEqual},
        {20, IR::PinDecoration::LessEqual},
        {21, IR::PinDecoration::Sigma},
        {26, IR::PinDecoration::And},
        {27, IR::PinDecoration::Inverter},
        {28, IR::PinDecoration::Or},
        {29, IR::PinDecoration::Xor},
        {34, IR::PinDecoration::BidirectionalSignalFlow}};  ///< 原生外部装饰编码。
    static const QMap<int, IR::PinDecoration> outerEdgeMap{
        {1, IR::PinDecoration::Dot},
        {4, IR::PinDecoration::ActiveLow},
        {17, IR::PinDecoration::ActiveLowOutput}};  ///< 原生外缘装饰编码。
    if (innerEdge == 3 && outerEdge == 1)
        pin.style.decoration = IR::PinDecoration::InvertedClock;
    else if (outerEdge)
        pin.style.decoration = outerEdgeMap.value(outerEdge);
    else if (innerEdge == 3)
        pin.style.decoration = IR::PinDecoration::Clock;
    else if (inside)
        pin.style.decoration = insideMap.value(inside);
    else if (outside)
        pin.style.decoration = outsideMap.value(outside);
    if ((innerEdge && innerEdge != 3) || (outerEdge && !outerEdgeMap.contains(outerEdge)) ||
        (inside && !insideMap.contains(inside)) || (outside && !outsideMap.contains(outside)) ||
        ((inside || outside) && (innerEdge || outerEdge)) || (inside && outside))
        diagnostics->add(Parser::ParseSeverity::Warning,
                         Parser::ParseScope::Field,
                         QStringLiteral("Altium 引脚装饰无法完整表达 %1/%2/%3/%4")
                             .arg(innerEdge)
                             .arg(outerEdge)
                             .arg(inside)
                             .arg(outside),
                         pin.designator);
}

/**
 * @brief 将单条记录转换为引脚 IR。
 * @param record Altium 记录。
 * @param diagnostics 诊断接收器。
 * @return 引脚 IR；非引脚记录返回空。
 */
std::optional<IR::SymbolPinIR> convertPinRecord(const AltiumSchLibReader::Record& record,
                                                Parser::ParseDiagnostics* diagnostics) {
    IR::SymbolPinIR pin;  ///< 引脚 IR。
    pin.name = paramValue(record.parameters, QStringLiteral("NAME"));
    pin.designator = paramValue(record.parameters, QStringLiteral("DESIGNATOR"));
    bool valid = true;  ///< 所有已提供的几何字段必须是合法整数。
    const auto integer = [&](const QString& key, int fallback) {  // 参数名与省略时的默认值。
        const QString value = paramValue(record.parameters, key);  ///< 原始字段。
        if (value.isNull())
            return fallback;
        bool ok = false;  ///< 拒绝将非法数字解释为零。
        const int number = value.toInt(&ok);  ///< DXP 坐标、分数格或引脚方向编码。
        valid = valid && ok;
        return number;
    };
    const auto coordinate = [&](const QString& key) {  // 参数记录以 DXP 整数和十万分之一余量表示坐标。
        return (integer(key, 0) + integer(key + "_FRAC", 0) / 100000.0) * 0.254;
    };
    const QPointF body(coordinate("LOCATION.X"), coordinate("LOCATION.Y"));  ///< 主体端毫米坐标。
    const double length = coordinate("PINLENGTH");  ///< 引脚长度，包含分数格。
    const int flags = integer("PINCONGLOMERATE", 0);  ///< 优先采用原生引脚标志中的方向。
    const int orientation = paramValue(record.parameters, "PINCONGLOMERATE").isNull()
                                ? integer("ORIENTATION", 0)
                                : (flags & 3);  ///< 兼容单独存放方向的记录。
    const int electrical = integer("ELECTRICAL", 0);  ///< 缺省原生编码为输入。
    const int innerEdge = integer("SYMBOL_INNEREDGE", 0);  ///< 内侧边缘标志。
    const int outerEdge = integer("SYMBOL_OUTEREDGE", 0);  ///< 外侧边缘标志。
    const int inside = integer("SYMBOL_INNER", 0);  ///< 内侧图形。
    const int outside = integer("SYMBOL_OUTER", 0);  ///< 外侧图形。
    if (!valid || flags < 0 || flags > 255 || orientation < 0 || orientation > 3 || length <= 0) {
        diagnostics->add(
            Parser::ParseSeverity::Error, Parser::ParseScope::Field, QStringLiteral("Altium 引脚字段或几何参数非法"));
        return std::nullopt;
    }
    setPinAttributes(pin, electrical, flags, innerEdge, outerEdge, inside, outside, diagnostics);
    setPinGeometry(pin, body, length, orientation);
    return pin;
}

/**
 * @brief 解析二进制引脚记录载荷。
 * @param payload 记录载荷（不含块标志）。
 * @param diagnostics 诊断接收器。
 * @return 引脚 IR。
 */
std::optional<IR::SymbolPinIR> convertBinaryPinPayload(const QByteArray& payload,
                                                       Parser::ParseDiagnostics* diagnostics) {
    IR::SymbolPinIR pin;  ///< 引脚 IR。
    AltiumBinaryReader reader(payload);  ///< 二进制读取器。
    int32_t recordType = 0;  ///< 记录类型。
    uint8_t unknown = 0;  ///< 未知字节。
    int16_t ownerPartId = 0;  ///< 部件归属。
    if (!reader.readInt32(&recordType) || recordType != 2 || !reader.readUInt8(&unknown) ||
        !reader.readInt16(&ownerPartId)) {
        if (diagnostics)
            diagnostics->add(Parser::ParseSeverity::Error,
                             Parser::ParseScope::Field,
                             QStringLiteral("Altium 二进制引脚头截断或类型无效"));
        return std::nullopt;
    }
    uint8_t displayMode = 0;  ///< 显示模式。
    uint8_t innerEdge = 0;  ///< 内缘装饰。
    uint8_t outerEdge = 0;  ///< 外缘装饰。
    uint8_t inside = 0;  ///< 内部装饰。
    uint8_t outside = 0;  ///< 外部装饰。
    QString description;  ///< 描述短串。
    uint8_t formalType = 0;  ///< 形式类型。
    uint8_t electricalType = 0;  ///< 电气类型。
    uint8_t conglomerate = 0;  ///< 组合标志（方向与显示位）。
    int16_t lengthDxp = 0;  ///< 引脚长度 DXP。
    int16_t locationX = 0;  ///< 主体端 X DXP。
    int16_t locationY = 0;  ///< 主体端 Y DXP。
    uint32_t color = 0;  ///< 颜色。
    QString name;  ///< 引脚名称。
    QString designator;  ///< 引脚编号。

    QString swapGroup;  ///< 交换分组短串。
    QString sequence;  ///< 部件和顺序短串。
    QString defaultValue;  ///< 部分版本在记录结尾附带默认值。
    if (!reader.readUInt8(&displayMode) || !reader.readUInt8(&innerEdge) || !reader.readUInt8(&outerEdge) ||
        !reader.readUInt8(&inside) || !reader.readUInt8(&outside) || !reader.readPascalShortString(&description) ||
        !reader.readUInt8(&formalType) || !reader.readUInt8(&electricalType) || !reader.readUInt8(&conglomerate) ||
        !reader.readInt16(&lengthDxp) || !reader.readInt16(&locationX) || !reader.readInt16(&locationY) ||
        !reader.readUInt32(&color) || !reader.readPascalShortString(&name) ||
        !reader.readPascalShortString(&designator) || !reader.readPascalShortString(&swapGroup) ||
        !reader.readPascalShortString(&sequence) ||
        (reader.remaining() > 0 && !reader.readPascalShortString(&defaultValue)) || reader.remaining() != 0 ||
        lengthDxp <= 0) {
        diagnostics->add(Parser::ParseSeverity::Error,
                         Parser::ParseScope::Field,
                         QStringLiteral("Altium 二进制引脚字段或长度无效，偏移 %1：%2")
                             .arg(reader.position())
                             .arg(reader.errorString()));
        return std::nullopt;
    }
    pin.name = name;
    pin.designator = designator;
    setPinAttributes(pin, electricalType, conglomerate, innerEdge, outerEdge, inside, outside, diagnostics);
    setPinGeometry(pin, QPointF(locationX * 0.254, locationY * 0.254), lengthDxp * 0.254, conglomerate & 0x03);
    return pin;
}

/**
 * @brief 读取连续的实现及映射记录，仅依据显式封装类型建立关联。
 * @param symbol 当前组件。
 * @param record 实现、映射或参数记录。
 * @param diagnostics 不可表达的多文件关联和损坏映射。
 */
bool appendImplementation(IR::SymbolComponentIR& symbol,
                          const AltiumSchLibReader::Record& record,
                          Parser::ParseDiagnostics& diagnostics) {
    const auto value = [&](const QString& key) {
        return paramValue(record.parameters, key);
    };  ///< 不区分字段名大小写。
    const auto reject = [&](const QString& message) {  // 不将含错误映射的符号交给下游。
        diagnostics.add(Parser::ParseSeverity::Error, Parser::ParseScope::Symbol, message, symbol.name);
        return false;
    };
    if (record.recordType == 44)
        return true;
    if (record.recordType == 45) {
        IR::SymbolModelIR model;  ///< 当前实现，紧随的映射与参数从属于此项。
        model.name = value("MODELNAME").trimmed();
        model.type = value("MODELTYPE").trimmed().toUpper();
        if (model.name.isEmpty() || model.type.isEmpty())
            return reject(QStringLiteral("SchLib 实现缺少模型名称或类型"));
        const QString count = value("DATAFILECOUNT");  ///< IR 仅能保留一个文件引用。
        if (!count.isEmpty() && count != "1" && count != "0")
            return reject(QStringLiteral("SchLib 模型文件数量无法表达：%1").arg(count));
        model.fileKind = value("MODELDATAFILEKIND1");
        model.fileEntity = value("MODELDATAFILEENTITY1");
        if (model.type == "PCBLIB") {
            if (symbol.footprintNames.contains(model.name))
                return reject(QStringLiteral("SchLib 重复的封装实现 %1").arg(model.name));
            if (value("ISCURRENT").compare("T", Qt::CaseInsensitive) == 0) {
                if (!symbol.footprintName.isEmpty())
                    return reject(QStringLiteral("SchLib 具有多个当前封装"));
                symbol.footprintName = model.name;
                symbol.footprintNames.prepend(model.name);
            } else
                symbol.footprintNames.append(model.name);
        }
        symbol.models.append(model);
        return true;
    }
    if (symbol.models.isEmpty())
        return reject(QStringLiteral("SchLib 映射没有所属模型"));
    auto& model = symbol.models.last();  ///< 当前实现作用域。
    if (record.recordType == 47) {
        const QString pin = value("DESINTF");  ///< 来源接口编号。
        const QString pad = value("DESIMP0");  ///< 目标焊盘编号。
        if (pin.isEmpty() || pad.isEmpty() || value("DESIMPCOUNT") != "1" || model.pinMappings.contains(pin))
            return reject(QStringLiteral("SchLib 引脚 %1 的模型映射缺失、重复或非一对一").arg(pin));
        model.pinMappings.insert(pin, pad);
    } else if (record.recordType == 48) {
        for (auto it = record.parameters.cbegin(); it != record.parameters.cend(); ++it) {  // 保留模型参数的原始键名。
            if (it.key().compare("RECORD", Qt::CaseInsensitive) != 0 &&
                it.key().compare("OWNERINDEX", Qt::CaseInsensitive) != 0)
                model.parameters.insert(it.key(), it.value());
        }
    }
    return true;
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
                               QStringLiteral("无法解析 SchLib 文件 %1：%2").arg(filePath, reader.errorString()));
        return result;
    }
    result.recognized = true;

    const QVector<AltiumSchLibReader::ComponentInfo> components = reader.components();  ///< 组件目录。
    if (components.isEmpty()) {
        result.diagnostics.add(
            Parser::ParseSeverity::Warning, Parser::ParseScope::File, QStringLiteral("SchLib 中未找到组件"));
        return result;
    }

    QMap<QString, QByteArray> images;  ///< 全库共享图片数据，外部路径不参与文件读取。
    QVector<AltiumSchLibReader::ImageStorageEntry> entries;  ///< 底层库图片目录。
    if (!reader.readImageStorage(&entries, &images)) {
        result.diagnostics.add(Parser::ParseSeverity::Error, Parser::ParseScope::File, reader.errorString());
        return result;
    }
    entries.clear();
    for (const AltiumSchLibReader::ComponentInfo& info : components) {  // 当前组件。
        IR::SymbolComponentIR symbol;  ///< 当前符号 IR。
        symbol.name = info.name;
        symbol.partCount = info.partCount > 0 ? info.partCount : 1;
        QVector<AltiumSchLibReader::Record> records;  ///< 组件记录。
        if (!reader.readComponentRecords(info.name, &records)) {
            // 读取失败不得静默输出残缺符号；记 Error 并跳过该组件。
            result.diagnostics.add(
                Parser::ParseSeverity::Error,
                Parser::ParseScope::Symbol,
                QStringLiteral("Altium 组件 %1 记录读取失败，已跳过：%2").arg(info.name, reader.errorString()),
                info.name);
            continue;
        }
        symbol.preserveLogicalOrigin = true;
        AltiumSchGraphicImporter graphics(
            symbol, result.diagnostics, reader.fonts(), images);  ///< 与引脚共用原始记录顺序。
        const QString declared =
            paramValue(records.first().parameters, "DISPLAYMODECOUNT");  ///< 仅在组件头显式声明时接受替代外形。
        const int modes = declared.isEmpty() ? 1 : declared.toInt();  ///< 显示外形与部件数无关。
        if (modes < 1) {
            result.diagnostics.add(Parser::ParseSeverity::Error,
                                   Parser::ParseScope::Symbol,
                                   QStringLiteral("SchLib 显示模式数量非法"),
                                   info.name);
            continue;
        }
        QMap<int, QMap<QString, int>> pinSets;  ///< 各模式按部件、物理编号和电气类型比较多重集。
        bool alternative = false;  ///< 是否忽略了明确标记的替代外形。
        bool damaged = false;  ///< 禁止将部分引脚丢失的组件暴露为可用符号。
        for (const AltiumSchLibReader::Record& record : records) {  // 当前记录。
            if (!record.hasParameters &&
                (record.flags == AltiumConstants::SCH_BLOCK_FLAG_BINARY_PIN) != (record.recordType == 2)) {
                result.diagnostics.add(Parser::ParseSeverity::Error,
                                       Parser::ParseScope::Symbol,
                                       QStringLiteral("Altium 二进制引脚块标志与记录类型不匹配"),
                                       info.name);
                damaged = true;
                break;
            }
            const int mode = qMax(0, record.ownerPartDisplayMode);  ///< 省略的模式号按默认模式处理。
            if (mode >= modes) {
                result.diagnostics.add(Parser::ParseSeverity::Error,
                                       Parser::ParseScope::Symbol,
                                       QStringLiteral("SchLib 记录超出声明的显示模式范围"),
                                       info.name);
                damaged = true;
                break;
            }
            if (mode > 0) {
                alternative = true;
                if (record.recordType != 2)
                    continue;
            }
            if (record.hasParameters && record.recordType >= 44 && record.recordType <= 48) {
                if (!appendImplementation(symbol, record, result.diagnostics)) {
                    damaged = true;
                    break;
                }
                continue;
            }
            if (record.recordType != 2) {
                if (!graphics.append(record)) {
                    damaged = true;
                    break;
                }
                continue;
            }
            auto pin = record.hasParameters ? convertPinRecord(record, &result.diagnostics)
                                            : convertBinaryPinPayload(
                                                  record.payload, &result.diagnostics);  ///< 完整校验后才接收该引脚。
            if (!pin) {
                damaged = true;
                break;
            }
            if (modes > 1) {
                const QString key = QString("%1/%2/%3")
                                        .arg(record.ownerPartId)
                                        .arg(int(pin->electricalType))
                                        .arg(pin->designator);  ///< 显示文字和图形位置允许不同。
                ++pinSets[mode][key];
                if (mode > 0)
                    continue;
            }
            // 读取器已按组件目录校验上界，公共部件不占用 IR 单元编号。
            pin->commonToAllParts = record.ownerPartId <= 0;
            pin->partIndex = qMax(0, record.ownerPartId - 1);
            graphics.order("P", pin->commonToAllParts ? -1 : pin->partIndex);
            symbol.pins.append(*pin);
        }
        if (damaged)
            continue;
        if (alternative) {
            const auto primary = pinSets.value(0);  ///< 默认外形的全部物理端点。
            for (auto it = pinSets.cbegin(); it != pinSets.cend(); ++it) {  // 禁止替代外形改变实际接线。
                if (it.value() != primary) {
                    result.diagnostics.add(Parser::ParseSeverity::Error,
                                           Parser::ParseScope::Symbol,
                                           QStringLiteral("SchLib 不同显示模式的物理引脚不一致"),
                                           info.name);
                    damaged = true;
                    break;
                }
            }
            if (damaged)
                continue;
            result.diagnostics.add(Parser::ParseSeverity::Warning,
                                   Parser::ParseScope::Symbol,
                                   QStringLiteral("SchLib %1 仅导入默认显示模式，未保留替代外形").arg(info.name),
                                   info.name);
        }
        if (symbol.pins.isEmpty()) {
            result.diagnostics.add(Parser::ParseSeverity::Warning,
                                   Parser::ParseScope::Symbol,
                                   QStringLiteral("Altium 组件 %1 未解析出引脚").arg(info.name),
                                   info.name);
        }
        if (symbol.footprintName.isEmpty() && symbol.footprintNames.size() == 1)
            symbol.footprintName = symbol.footprintNames.first();
        if (symbol.footprintName.isEmpty() && symbol.footprintNames.size() > 1)
            result.diagnostics.add(Parser::ParseSeverity::Warning,
                                   Parser::ParseScope::Symbol,
                                   QStringLiteral("SchLib 存在多个封装但没有标记当前实现"),
                                   info.name);
        result.symbols.append(symbol);
    }
    return result;
}

}  // namespace EasyKiConverter
