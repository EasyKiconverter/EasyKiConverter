#pragma once

#include "core/altium/readers/AltiumSchLibReader.h"
#include "core/ir/SymbolIR.h"
#include "core/parser/ParseDiagnostics.h"

#include <QHash>

namespace EasyKiConverter {

/**
 * @brief 在单个 SchLib 组件内按读取顺序恢复图形与部件局部序号。
 */
class AltiumSchGraphicImporter {
public:
    /**
     * @brief 绑定当前组件及其导入诊断。
     * @param symbol 目标组件。
     * @param diagnostics 文件诊断。
     */
    AltiumSchGraphicImporter(IR::SymbolComponentIR& symbol, Parser::ParseDiagnostics& diagnostics)
        : m_symbol(symbol), m_diagnostics(diagnostics) {}

    /**
     * @brief 记录当前部件的下一项，公共图形的部件索引为负一。
     * @param type 图形类别标识。
     * @param part 部件索引。
     */
    void order(const QString& type, int part) {
        m_symbol.graphicOrder.append({type, m_indices[part][type]++, part});
    }

    /**
     * @brief 导入已通过底层记录边界检查的图元。
     * @param record 原始图形记录。
     * @return 字段损坏或无法分离显示模式时返回假。
     */
    bool append(const AltiumSchLibReader::Record& record) {
        if (record.recordType == 1)
            return true;
        if (record.ownerPartDisplayMode > 0) {
            m_diagnostics.add(Parser::ParseSeverity::Error,
                              Parser::ParseScope::Symbol,
                              QStringLiteral("SchLib 图元使用不支持的显示模式 %1").arg(record.ownerPartDisplayMode),
                              m_symbol.name);
            return false;
        }
        m_fields.clear();
        for (auto it = record.parameters.cbegin(); it != record.parameters.cend();
             ++it) {  // 一次建立字段索引，避免多顶点图形逐点遍历参数。
            m_fields.insert(it.key().toUpper(), it.value());
        }
        m_part = record.ownerPartId <= 0 ? (m_symbol.partCount > 1 ? -1 : 0) : record.ownerPartId - 1;
        // 按原始记录类型追加图形，不能按图形类别重排。
        switch (record.recordType) {
            case 10:
            case 14: {
                IR::SymbolRectangleIR rect;  ///< 圆角矩形保留两个独立半径。
                rect.x0 = coordinate("LOCATION.X");
                rect.y0 = coordinate("LOCATION.Y");
                rect.x1 = coordinate("CORNER.X");
                rect.y1 = coordinate("CORNER.Y");
                if (record.recordType == 10) {
                    rect.cornerRadiusX = coordinate("CORNERXRADIUS");
                    rect.cornerRadiusY = coordinate("CORNERYRADIUS");
                }
                style(rect);
                m_symbol.rectangles.append(rect);
                order("R", m_part);
                break;
            }
            case 13:
            case 6: {
                IR::SymbolPolylineIR line;  ///< 直线按两点折线保存。
                if (record.recordType == 13)
                    line.points = {{coordinate("LOCATION.X"), coordinate("LOCATION.Y")},
                                   {coordinate("CORNER.X"), coordinate("CORNER.Y")}};
                else
                    line.points = vertices();
                style(line);
                m_symbol.polylines.append(line);
                order("PL", m_part);
                break;
            }
            case 7: {
                IR::SymbolPolygonIR polygon;  ///< 闭合多边形。
                polygon.points = vertices();
                style(polygon);
                m_symbol.polygons.append(polygon);
                order("PG", m_part);
                break;
            }
            default:
                m_diagnostics.add(Parser::ParseSeverity::Warning,
                                  Parser::ParseScope::Symbol,
                                  QStringLiteral("SchLib 未导入记录类型 %1").arg(record.recordType),
                                  m_symbol.name);
                break;
        }
        if (!m_valid)
            m_diagnostics.add(Parser::ParseSeverity::Error,
                              Parser::ParseScope::Symbol,
                              QStringLiteral("SchLib 图元 %1 的数值字段无效").arg(record.recordType),
                              m_symbol.name);
        return m_valid;
    }

private:
    /**
     * @brief 缺省与解析失败必须分别处理。
     * @param key 大写字段名。
     * @param fallback 省略时的默认值。
     */
    int integer(const QString& key, int fallback = 0) {
        const auto it = m_fields.constFind(key);  ///< 当前参数。
        if (it == m_fields.cend())
            return fallback;
        bool ok = false;  ///< 转换结果。
        const int number = it.value().toInt(&ok);  ///< 原始整数编码。
        m_valid = m_valid && ok;
        return number;
    }

    /**
     * @brief 合并 DXP 整数与带符号分数格，返回毫米。
     * @param key 坐标名称。
     */
    double coordinate(const QString& key) {
        const int fraction = integer(key + "_FRAC");  ///< 十万分之一格。
        m_valid = m_valid && fraction > -100000 && fraction < 100000;
        return (integer(key) + fraction / 100000.0) * 0.254;
    }

    /**
     * @brief 读取按一基序号排列的顶点。
     */
    QList<QPointF> vertices() {
        QList<QPointF> points;  ///< 顺序与源图形相同。
        const int count = integer("LOCATIONCOUNT");  ///< Reader 已验证数量上限。
        for (int i = 1; i <= count; ++i) {  // 当前顶点。
            const QString suffix = QString::number(i);  ///< 原始顶点字段后缀。
            points.append({coordinate("X" + suffix), coordinate("Y" + suffix)});
        }
        return points;
    }

    /**
     * @brief 按原生低字节红色的顺序展开颜色。
     * @param value 原始颜色。
     */
    static QColor color(int value) {
        return QColor(value & 255, (value >> 8) & 255, (value >> 16) & 255);
    }

    /**
     * @brief 保留部件、线条和填充样式。
     * @param shape 当前几何图形。
     */
    template <typename Shape>
    void style(Shape& shape) {
        shape.partIndex = m_part;
        shape.strokeColor = color(integer("COLOR"));
        shape.fillColor = color(integer("AREACOLOR", 0xffffff));
        shape.isFilled = m_fields.value("ISSOLID").compare("T", Qt::CaseInsensitive) == 0;
        const int width = integer("LINEWIDTH");  ///< 线宽档位。
        constexpr double mils[] = {1, 2, 4, 6};  ///< 各档对应的代表线宽。
        const int code = integer("LINESTYLEEXT", integer("LINESTYLE"));  ///< 扩展样式优先。
        if (width < 0 || width > 3 || code < 0 || code > 2)
            m_diagnostics.add(Parser::ParseSeverity::Warning,
                              Parser::ParseScope::Field,
                              QStringLiteral("SchLib 未知线宽或样式 %1/%2，使用默认档位").arg(width).arg(code),
                              m_symbol.name);
        shape.strokeWidth = mils[width >= 0 && width < 4 ? width : 0] * 0.0254;
        shape.strokeStyle = code == 1   ? IR::StrokeStyle::Dashed
                            : code == 2 ? IR::StrokeStyle::Dotted
                                        : IR::StrokeStyle::Solid;
    }

    IR::SymbolComponentIR& m_symbol;  ///< 当前符号。
    Parser::ParseDiagnostics& m_diagnostics;  ///< 导入诊断。
    QHash<int, QHash<QString, int>> m_indices;  ///< 部件内各类图形的局部序号。
    QHash<QString, QString> m_fields;  ///< 当前记录的大小写无关索引。
    int m_part = 0;  ///< 当前图形的部件。
    bool m_valid = true;  ///< 已处理字段是否全部有效。
};

}  // namespace EasyKiConverter
