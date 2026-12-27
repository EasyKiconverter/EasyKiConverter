#pragma once

/**
 * @file KicadSymbolModel.h
 * @brief KiCad 符号库（.kicad_sym）的格式专用模型。
 * @details 只描述 KiCad S-expression 方言中可证实的字段语义，保留原始 token
 *          和未知节点，供解析器填充、由转换器映射到统一 IR。
 */

#include "core/parser/TextParsers.h"

#include <QList>
#include <QPointF>
#include <QString>

namespace EasyKiConverter::Parser {

/**
 * @brief 符号库长度单位。
 * @details 现代 .kicad_sym（20211014 及之后）坐标与长度固定为毫米。
 */
enum class KicadSymbolLengthUnit {
    Unknown,  ///< 单位未知，转换阶段记诊断。
    Millimeter  ///< 毫米（现代 .kicad_sym 唯一单位）。
};

/**
 * @brief 符号属性（property）字段。
 */
struct KicadSymbolProperty {
    QString name;  ///< 属性名称（如 Reference、Value、Footprint）。
    QString value;  ///< 属性值文本，已处理引号转义。
    int id = -1;  ///< 属性编号；缺失时保持 -1。
    double x = 0.0;  ///< 属性锚点 X 坐标（mm）。
    double y = 0.0;  ///< 属性锚点 Y 坐标（mm）。
    double angle = 0.0;  ///< 属性文本旋转角（度）。
    bool hidden = false;  ///< 属性是否隐藏。
    double fontSizeMm = 0.0;  ///< 属性字号（mm，0 表示未提供）。
    double thicknessMm = 0.0;  ///< 属性笔画宽度（mm，0 表示未提供）。
    int line = 0;  ///< 属性节点的源文件行号。
};

/**
 * @brief 符号引脚（pin）字段。
 */
struct KicadSymbolPin {
    QString name;  ///< 引脚名称原文；"~" 表示空名称。
    QString number;  ///< 引脚编号原文。
    QString etype;  ///< 电气类型 token（input、power_in 等），保留原文。
    QString style;  ///< 图形样式 token（line、inverted_clock 等），保留原文。
    double x = 0.0;  ///< 引脚连接端 X 坐标（mm）。
    double y = 0.0;  ///< 引脚连接端 Y 坐标（mm）。
    double angle = 0.0;  ///< 引脚朝向角度（度，KiCad 约定指向主体）。
    double length = 0.0;  ///< 引脚长度（mm）。
    bool nameHidden = false;  ///< 引脚名称是否隐藏（name_hide）。
    bool numHidden = false;  ///< 引脚编号是否隐藏（num_hide）。
    bool hidden = false;  ///< 整个引脚是否隐藏。
    int line = 0;  ///< 引脚节点的源文件行号。
};

/**
 * @brief 矩形图元。
 */
struct KicadSymbolRectangle {
    double x0 = 0.0;  ///< 起点 X 坐标（mm）。
    double y0 = 0.0;  ///< 起点 Y 坐标（mm）。
    double x1 = 0.0;  ///< 终点 X 坐标（mm）。
    double y1 = 0.0;  ///< 终点 Y 坐标（mm）。
    double strokeWidth = 0.0;  ///< 描边宽度（mm）。
    QString strokeType;  ///< 描边线型 token，保留原文。
    QString fillType;  ///< 填充类型 token（none、background、outline）。
    int line = 0;  ///< 图元节点的源文件行号。
};

/**
 * @brief 折线图元。
 */
struct KicadSymbolPolyline {
    QList<QPointF> points;  ///< 顶点序列（mm）。
    double strokeWidth = 0.0;  ///< 描边宽度（mm）。
    QString strokeType;  ///< 描边线型 token，保留原文。
    QString fillType;  ///< 填充类型 token，保留原文。
    int line = 0;  ///< 图元节点的源文件行号。
};

/**
 * @brief 圆形图元。
 */
struct KicadSymbolCircle {
    double x = 0.0;  ///< 圆心 X 坐标（mm）。
    double y = 0.0;  ///< 圆心 Y 坐标（mm）。
    double radius = 0.0;  ///< 半径（mm）。
    double strokeWidth = 0.0;  ///< 描边宽度（mm）。
    QString strokeType;  ///< 描边线型 token，保留原文。
    QString fillType;  ///< 填充类型 token，保留原文。
    int line = 0;  ///< 图元节点的源文件行号。
};

/**
 * @brief 三点圆弧图元。
 */
struct KicadSymbolArc {
    double x0 = 0.0;  ///< 起点 X 坐标（mm）。
    double y0 = 0.0;  ///< 起点 Y 坐标（mm）。
    double xm = 0.0;  ///< 中点 X 坐标（mm）。
    double ym = 0.0;  ///< 中点 Y 坐标（mm）。
    double x1 = 0.0;  ///< 终点 X 坐标（mm）。
    double y1 = 0.0;  ///< 终点 Y 坐标（mm）。
    double strokeWidth = 0.0;  ///< 描边宽度（mm）。
    QString strokeType;  ///< 描边线型 token，保留原文。
    QString fillType;  ///< 填充类型 token，保留原文。
    int line = 0;  ///< 图元节点的源文件行号。
};

/**
 * @brief 文本图元。
 */
struct KicadSymbolText {
    QString text;  ///< 文本内容原文。
    double x = 0.0;  ///< 文本锚点 X 坐标（mm）。
    double y = 0.0;  ///< 文本锚点 Y 坐标（mm）。
    double angle = 0.0;  ///< 文本旋转角（度）。
    double fontSizeMm = 0.0;  ///< 字号（mm）。
    double thicknessMm = 0.0;  ///< 笔画宽度（mm）。
    bool bold = false;  ///< 是否粗体。
    bool italic = false;  ///< 是否斜体。
    bool hidden = false;  ///< 是否隐藏。
    int line = 0;  ///< 文本节点的源文件行号。
};

/**
 * @brief 符号子单元（NAME_u_s）。
 * @details 无嵌套子单元的符号使用隐式单元（unitIndex=1）；unitIndex=0 表示
 *          多单元符号的公共图形（Part Zero）。
 */
struct KicadSymbolUnit {
    QString name;  ///< 子单元节点名称（如 "FOO_1_1"）。
    int unitIndex = 1;  ///< 单元编号：0=公共，1..N=各部件。
    int bodyStyle = 1;  ///< 外形样式编号（1=普通，2=DeMorgan）。
    QList<KicadSymbolPin> pins;  ///< 子单元引脚列表。
    QList<KicadSymbolRectangle> rectangles;  ///< 子单元矩形列表。
    QList<KicadSymbolPolyline> polylines;  ///< 子单元折线列表。
    QList<KicadSymbolCircle> circles;  ///< 子单元圆形列表。
    QList<KicadSymbolArc> arcs;  ///< 子单元圆弧列表。
    QList<KicadSymbolText> texts;  ///< 子单元文本列表。
    QList<SExpressionNode> unknownItems;  ///< 未知图元节点，降级保留。
    int line = 0;  ///< 子单元节点的源文件行号。
};

/**
 * @brief 单个符号定义。
 */
struct KicadSymbolModel {
    QString name;  ///< 符号名称（顶层 symbol 节点的名称）。
    QString extendsName;  ///< 派生父符号名称；非派生时为空。
    bool inBom = true;  ///< 是否进入 BOM（in_bom）。
    bool onBoard = true;  ///< 是否上板（on_board）。
    bool pinNamesHidden = false;  ///< 符号级引脚名称隐藏（pin_names hide）。
    bool pinNumbersHidden = false;  ///< 符号级引脚编号隐藏（pin_numbers hide）。
    QList<KicadSymbolProperty> properties;  ///< 属性列表，保留原始顺序。
    QList<KicadSymbolUnit> units;  ///< 子单元列表；至少包含一个隐式单元。
    QList<SExpressionNode> unknownItems;  ///< 未知符号级节点，降级保留。
    int line = 0;  ///< 符号节点的源文件行号。
};

/**
 * @brief 整个 .kicad_sym 符号库。
 */
struct KicadSymbolLibrary {
    int version = 0;  ///< 文件版本号（version 字段，0 表示缺失）。
    QString generator;  ///< 生成器名称（generator 字段）。
    KicadSymbolLengthUnit lengthUnit = KicadSymbolLengthUnit::Millimeter;  ///< 坐标长度单位。
    QList<KicadSymbolModel> symbols;  ///< 顶层符号列表，保留文件顺序。
    QList<SExpressionNode> unknownItems;  ///< 未知库级节点，降级保留。
};

}  // namespace EasyKiConverter::Parser
