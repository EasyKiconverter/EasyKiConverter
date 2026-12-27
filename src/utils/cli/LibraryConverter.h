#pragma once

/**
 * @file LibraryConverter.h
 * @brief CLI 符号库转换器：导入库文件 → IR → 目标符号库。
 */

#include "BaseConverter.h"

namespace EasyKiConverter {

/**
 * @brief 库格式转换子命令执行器。
 * @details 复用 LibraryImportService 完成导入，再通过 SymbolExportStage 的 IR 直通写出目标库。
 */
class LibraryConverter : public BaseConverter {
    Q_OBJECT

public:
    /**
     * @brief 构造库转换器。
     * @param context CLI 共享上下文。
     * @param parent 父对象指针。
     */
    explicit LibraryConverter(CliContext* context, QObject* parent = nullptr);

    /**
     * @brief 执行库导入与导出。
     * @return 输入与导出全部成功时返回 true；部分失败或全部失败均返回 false。
     */
    bool execute() override;
};

}  // namespace EasyKiConverter
