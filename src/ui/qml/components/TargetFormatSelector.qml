import QtQuick
import QtQuick.Layouts
import "../styles"

/**
 * 导出目标选择器：复用 FormatSelector，风格与输入目标选择器一致。
 */
FormatSelector {
    id: root
    property var targetModel
    labelText: qsTranslate("MainWindow", "输出格式")
    items: targetModel ? targetModel.availableTargets : []
    currentIndex: targetModel ? targetModel.currentIndex : -1
    description: targetModel ? descriptionFor(targetModel.currentTargetId) : ""
    onSelected: function (index) {
        if (root.targetModel)
            root.targetModel.currentIndex = index;
    }
    function descriptionFor(targetId) {
        if (targetId === "kicad")
            return qsTranslate("MainWindow", ".kicad_sym / .kicad_mod");
        if (targetId === "altium")
            return qsTranslate("MainWindow", ".SchLib / .PcbLib");
        if (targetId === "horizon")
            return qsTranslate("MainWindow", "Horizon EDA 原生 Pool：导出后自动更新官方索引并注册到 Horizon；已运行的 Horizon 需要重新加载或重启。");
        if (targetId === "xpedition")
            return qsTranslate("MainWindow", "_Symbols.zip / _Footprints.zip");
        if (targetId === "pads")
            return qsTranslate("MainWindow", ".c/.p/.d 符号、器件和 PCB 封装");
        if (targetId === "eagle")
            return qsTranslate("MainWindow", ".lbr 符号、封装和器件");
        if (targetId === "pcad")
            return qsTranslate("MainWindow", ".lia 原理图和 PCB 库");
        if (targetId === "cadstar")
            return qsTranslate("MainWindow", ".lib 符号、封装和器件");
        if (targetId === "allegro")
            return qsTranslate("MainWindow", "符号、封装导入包和 3D 数据");
        if (targetId === "orcad")
            return qsTranslate("MainWindow", "OrCAD XML 符号库（封装名称关联）");
        return "";
    }
}
