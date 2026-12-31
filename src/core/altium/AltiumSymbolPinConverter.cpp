#include "AltiumSymbolPinConverter.h"

#include "utils/AltiumCoord.h"
#include "utils/AltiumLayerMap.h"
#include "utils/AltiumSymbolConversionUtils.h"

#include <cmath>

namespace EasyKiConverter {

/**
 * @brief 根据 IR 引脚装饰枚举填充 Altium IEEE 图形字段。
 * @param pin 统一 IR 中的引脚。
 * @param altiumPin 待更新的 Altium 引脚记录。
 */
void applyPinDecoration(const IR::SymbolPinIR& pin, AltiumSchPin& altiumPin) {
    // 将 IR 装饰枚举映射为 Altium 的内侧、外侧和边缘图形编号。
    switch (pin.style.decoration) {
        case IR::PinDecoration::Dot:
            altiumPin.symbolOuterEdge = 1;
            break;
        case IR::PinDecoration::ActiveLow:
            altiumPin.symbolOuterEdge = 4;
            break;
        case IR::PinDecoration::Clock:
            altiumPin.symbolInnerEdge = 3;
            break;
        case IR::PinDecoration::InvertedClock:
            altiumPin.symbolInnerEdge = 3;
            altiumPin.symbolOuterEdge = 1;
            break;
        case IR::PinDecoration::OpenCollector:
            altiumPin.symbolInside = 9;
            break;
        case IR::PinDecoration::OpenEmitter:
            altiumPin.symbolInside = 23;
            break;
        case IR::PinDecoration::HiZ:
            altiumPin.symbolInside = 10;
            break;
        case IR::PinDecoration::Pulse:
            altiumPin.symbolInside = 12;
            break;
        case IR::PinDecoration::Postponed:
            altiumPin.symbolInside = 8;
            break;
        case IR::PinDecoration::ShiftLeft:
            altiumPin.symbolInside = 30;
            break;
        case IR::PinDecoration::AnalogInput:
            altiumPin.symbolOutside = 5;
            break;
        case IR::PinDecoration::NoConnect:
            altiumPin.symbolOutside = 6;
            break;
        case IR::PinDecoration::GroupLine:
            altiumPin.symbolOutside = 15;
            break;
        case IR::PinDecoration::FlagRight:
            altiumPin.symbolOutside = 33;
            break;
        case IR::PinDecoration::FlagLeft:
            altiumPin.symbolOutside = 2;
            break;
        case IR::PinDecoration::ShiftRight:
            altiumPin.symbolInside = 7;
            break;
        case IR::PinDecoration::HighCurrent:
            altiumPin.symbolInside = 11;
            break;
        case IR::PinDecoration::Schmitt:
            altiumPin.symbolInside = 13;
            break;
        case IR::PinDecoration::Delay:
            altiumPin.symbolInside = 14;
            break;
        case IR::PinDecoration::ActiveLowOutput:
            altiumPin.symbolOuterEdge = 17;
            break;
        case IR::PinDecoration::OpenCollectorPullUp:
            altiumPin.symbolInside = 22;
            break;
        case IR::PinDecoration::OpenEmitterPullUp:
            altiumPin.symbolInside = 24;
            break;
        case IR::PinDecoration::DigitalInput:
            altiumPin.symbolOutside = 25;
            break;
        case IR::PinDecoration::GroupBinary:
            altiumPin.symbolOutside = 16;
            break;
        case IR::PinDecoration::InputOutput:
            altiumPin.symbolOutside = 31;
            break;
        case IR::PinDecoration::OpenCircuitOutput:
            altiumPin.symbolInside = 32;
            break;
        case IR::PinDecoration::Pi:
            altiumPin.symbolOutside = 18;
            break;
        case IR::PinDecoration::GreaterEqual:
            altiumPin.symbolOutside = 19;
            break;
        case IR::PinDecoration::LessEqual:
            altiumPin.symbolOutside = 20;
            break;
        case IR::PinDecoration::Sigma:
            altiumPin.symbolOutside = 21;
            break;
        case IR::PinDecoration::And:
            altiumPin.symbolOutside = 26;
            break;
        case IR::PinDecoration::Inverter:
            altiumPin.symbolOutside = 27;
            break;
        case IR::PinDecoration::Or:
            altiumPin.symbolOutside = 28;
            break;
        case IR::PinDecoration::Xor:
            altiumPin.symbolOutside = 29;
            break;
        case IR::PinDecoration::BidirectionalSignalFlow:
            altiumPin.symbolOutside = 34;
            break;
        default:
            break;
    }
}

/**
 * @brief 根据电气类型补充 Altium IEEE 装饰。
 * @param pin 统一 IR 中的引脚。
 * @param altiumPin 待更新的 Altium 引脚记录。
 */
void applyElectricalDecoration(const IR::SymbolPinIR& pin, AltiumSchPin& altiumPin) {
    // 对电气类型补充在来源数据中未显式声明的 IEEE 图形。
    switch (pin.electricalType) {
        case IR::PinElectricalType::OpenCollector:
            altiumPin.symbolInside = 9;
            break;
        case IR::PinElectricalType::OpenEmitter:
            altiumPin.symbolInside = 23;
            break;
        default:
            break;
    }
}

/**
 * @brief 转换引脚基础几何、显示属性、电气类型和装饰。
 * @param pin 统一 IR 中的引脚。
 * @return 转换后的 Altium 引脚记录。
 */
AltiumSchPin AltiumSymbolPinConverter::convert(const IR::SymbolPinIR& pin, bool preserveSourceTypes) {
    AltiumSchPin altiumPin;  // 转换后的 Altium 引脚记录。
    altiumPin.name = pin.name;
    altiumPin.designator = pin.designator;
    // Altium 原生约定：location 是引脚的主体端，连接端沿朝向向外偏移引脚长度；
    // EasyEDA 锚点是连接端，因此按朝向把锚点平移回主体端。
    altiumPin.orientation =
        static_cast<AltiumModels::PinOrientation>(AltiumLayerMap::toAltiumPinOrientation(pin.direction));
    // 先在原始单位舍入连接端，再平移到主体端，防止负分数格向零截断。
    const auto raw = [](double mm) { return std::round(mm / 0.0254 * 10000.0); };  ///< 毫米换算为整格原始单位。
    altiumPin.length = pin.length > 0.0 ? AltiumCoord::clampToInt32(raw(pin.length)) : 100000;
    double x = raw(pin.position.x());  ///< 保留足够范围以免平移时整数溢出。
    double y = raw(pin.position.y());  ///< 主体端纵坐标的中间结果。
    // 减去沿外向轴的引脚长度，得到 Altium 图线起点。
    switch (altiumPin.orientation) {
        case AltiumModels::PinOrientation::Right:
            x -= altiumPin.length;
            break;
        case AltiumModels::PinOrientation::Left:
            x += altiumPin.length;
            break;
        case AltiumModels::PinOrientation::Up:
            y -= altiumPin.length;
            break;
        case AltiumModels::PinOrientation::Down:
            y += altiumPin.length;
            break;
    }
    altiumPin.locationX = AltiumCoord::clampToInt32(x);
    altiumPin.locationY = AltiumCoord::clampToInt32(y);
    if (preserveSourceTypes) {
        // 保留源类型的映射分支：目录数据的引脚类型质量参差（被动元件常标
        // Input/Power），仅在用户显式开启时写入，供需要 ERC 检查的主动器件使用。
        altiumPin.electricalType =
            static_cast<AltiumModels::PinElectricalType>(AltiumLayerMap::toAltiumElectricalType(pin.electricalType));
    } else {
        // Altium 原生符号惯例：普通引脚一律为 Passive（输入/输出方向由网络表决定）。
        // EasyEDA 目录数据的引脚类型没有统一标准：同类被动元件常被标为 Input/Power，
        // 保留源类型会在被动元件上画出方向箭头，并与 Passive 焊盘产生 ERC 类型冲突。
        altiumPin.electricalType = AltiumModels::PinElectricalType::Passive;
    }
    // 原生引脚记录分别保留名称和编号的显示状态。
    altiumPin.showName = pin.display.showName;
    altiumPin.showDesignator = pin.display.showDesignator;
    altiumPin.isHidden = !pin.display.isVisible;
    // Altium 符号约定：引脚为纯黑色。toAltiumColor 会把黑色映射为默认深蓝，
    // 因此这里直接写 0x000000。
    altiumPin.color = 0x000000;

    if (pin.style.inverted || pin.hasDot)
        altiumPin.symbolOuterEdge = 1;
    if (pin.style.activeLow)
        altiumPin.symbolOuterEdge = 4;
    if (pin.style.clock || pin.hasClock)
        altiumPin.symbolInnerEdge = 3;

    applyPinDecoration(pin, altiumPin);
    applyElectricalDecoration(pin, altiumPin);
    altiumPin.ownerPartId = pin.commonToAllParts ? -1 : AltiumSymbolConversionUtils::toAltiumOwnerPartId(pin.partIndex);
    altiumPin.sourcePartIndex = pin.partIndex;
    return altiumPin;
}

}  // namespace EasyKiConverter
