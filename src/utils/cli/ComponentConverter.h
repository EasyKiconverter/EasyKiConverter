#ifndef COMPONENTCONVERTER_H
#define COMPONENTCONVERTER_H

#include "BaseConverter.h"

namespace EasyKiConverter {

/**
 * @brief 单个元器件转换器
 *
 * 处理单个元器件的转换逻辑。
 */
class ComponentConverter : public BaseConverter {
    Q_OBJECT

public:
    /**
     * @brief 构造函数
     * @param context CLI 上下文
     * @param parent 父对象指针
     */
    explicit ComponentConverter(CliContext* context, QObject* parent = nullptr);

    /**
     * @brief 析构函数
     */
    ~ComponentConverter() override = default;

    /**
     * @brief 执行单个元器件转换
     * @return 成功返回 true，失败返回 false
     */
    bool execute() override;
};

}  // namespace EasyKiConverter

#endif  // COMPONENTCONVERTER_H
