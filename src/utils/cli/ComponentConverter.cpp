#include "ComponentConverter.h"

#include "CliContext.h"
#include "services/BomParser.h"

#include <QCoreApplication>

namespace EasyKiConverter {

/**
 * @brief 创建单元件转换器。
 * @param context CLI 上下文。
 * @param parent Qt 对象父级。
 */
ComponentConverter::ComponentConverter(CliContext* context, QObject* parent) : BaseConverter(context, parent) {}

/**
 * @brief 执行单个元器件的预加载和导出。
 * @return 导出成功时返回 true。
 */
bool ComponentConverter::execute() {
    printMessage(QCoreApplication::translate("CliConverter", "开始转换单个元器件..."));
    if (!context()->parser().inputPlan().isEmpty())
        return runPlannedExport();

    QString componentId = context()->parser().componentId();  // 当前待转换的 LCSC 编号。
    if (componentId.isEmpty()) {
        setError(QCoreApplication::translate("CliConverter", "未指定元器件编号"));
        return false;
    }

    if (!BomParser::validateId(componentId)) {
        setError(QCoreApplication::translate("CliConverter", "元器件编号格式无效: %1").arg(componentId));
        return false;
    }

    printMessage(QCoreApplication::translate("CliConverter", "元器件编号: %1").arg(componentId));

    return runExport({componentId});
}

}  // namespace EasyKiConverter
