#pragma once

#include <QByteArray>
#include <QPointF>
#include <QString>

#include <vector>

namespace EasyKiConverter {

/**
 * @brief 三维模型的水平切片顶点（STEP 原始坐标系，毫米）。
 */
struct AltiumStepPoint {
    double x = 0.0;  ///< X 坐标（毫米）。
    double y = 0.0;  ///< Y 坐标（毫米）。
    double z = 0.0;  ///< Z 高度（毫米）。
};

/**
 * @brief 模型放置的平面投影框架：Altium 按 ROTX/ROTY/ROTZ 旋转 STEP 网格后再加
 *        XY 平移，故渲染坐标 = M·p_step + t（M 为三轴旋转矩阵的 2×2 左上块）。
 * @details 孔、脚、网格中心都只在各自的平面里比较；把封装焊盘坐标投回 STEP
 *          坐标系必须用 M⁻¹，否则绕 Z 轴旋转过的模型（EasyEDA 常配 90/270）
 *          的脚图案会与孔图案正交——脚看起来“在孔里”只是方形图案的巧合。
 *          完整投影是 渲染 = M·(x,y) + z·(R02,R12)，其中
 *          R02 = cosZ·sinY·cosX + sinZ·sinX，R12 = sinZ·sinY·cosX − cosZ·sinX。
 *          2×2 块单独成立当且仅当 R02 = R12 = 0，即 sinX = sinY = 0（rotX/rotY
 *          都是 180° 的整数倍）——此时 det = cosX·cosY = ±1，块同时非奇异。
 *          其余情形按 exact=false 上报，调用方必须放弃平面判定：
 *          · mirrored（rotX/rotY=180）：M 成为反射，手性反转，XY 投影仍正确，
 *            但 Z 被翻转，下降首触的“板下”语义不再适用；
 *          · 倾斜（|sinX| 或 |sinY| > 0）：被丢弃的 z 项给孔坐标带来最多
 *            模型高度 × sin(倾角) 的误差；
 *          · 绕 X/Y 转 ±90°：det = cosX·cosY = 0，块秩亏，toStep 只能原样
 *            返回渲染坐标，于是孔图案（渲染系）与脚图案（STEP 系）被拿去比较。
 */
struct AltiumModelFrame {
    double a = 1.0;  ///< M[0][0]。
    double b = 0.0;  ///< M[0][1]。
    double c = 0.0;  ///< M[1][0]。
    double d = 1.0;  ///< M[1][1]。
    bool mirrored = false;  ///< det(M) < 0（绕 X 或 Y 轴 180° 翻转所致）。
    double zx = 0.0;  ///< STEP X 对旋转后高度的贡献。
    double zy = 0.0;  ///< STEP Y 对旋转后高度的贡献。
    double zz = 1.0;  ///< STEP Z 对旋转后高度的贡献。
    bool exact = true;  ///< 2×2 块完整表达投影（rotX/rotY 均为 180° 整数倍）；
        ///< false 时平面比较（seating、XY 对位、端子自检）不适用。

    QPointF toRender(const QPointF& point) const;  ///< STEP 坐标 → 渲染平面坐标。
    QPointF toStep(const QPointF& point) const;  ///< 渲染平面坐标 → STEP 坐标。
    double angleToStep(double renderDeg) const;  ///< 方向角逆投影（度 → 度）。
};

/**
 * @brief 通孔在模型坐标系中的几何形状（毫米）。
 */
struct AltiumSeatingHole {
    /**
     * @brief 孔形状类型。
     */
    enum class Shape {
        Circle,  ///< 圆孔。
        Slot,  ///< 槽孔（胶囊形：线段 + 两端半圆）。
        Square,  ///< 方孔。
    };

    QPointF center;  ///< 孔中心（模型 STEP 坐标系，毫米）。
    double radius = 0.0;  ///< 钻孔半径（毫米）；方孔为半边长。
    Shape shape = Shape::Circle;  ///< 孔形状。
    double segmentHalfLength = 0.0;  ///< 槽孔中心线段半长（毫米）；圆孔为 0。
    double rotationDeg = 0.0;  ///< 孔轴线旋转角（模型坐标系，度）；方孔/槽孔使用。
};

/**
 * @brief 孔通行 seating 的结果。
 */
struct AltiumSeatingResult {
    bool valid = false;  ///< 是否找到坐面（存在不可穿孔的触板切片）。
    double seat = 0.0;  ///< 坐面 Z（毫米）：下降时最先触板的切片高度。
};

/**
 * @brief SMD 焊盘矩形（Altium 渲染坐标系，毫米）。
 */
struct AltiumSmdPadRect {
    QPointF center;  ///< 焊盘中心。
    double halfX = 0.0;  ///< 焊盘局部 X 向半宽。
    double halfY = 0.0;  ///< 焊盘局部 Y 向半宽。
    double rotDeg = 0.0;  ///< 焊盘旋转角（渲染系，度，逆时针）。
    bool round = false;  ///< 圆形焊盘（半径 = halfX，忽略旋转角）。
};

/**
 * @brief SMD「端子 ↔ 焊盘」自检结果（只报告，不改变放置）。
 */
struct AltiumSmdTerminalCheck {
    bool skipped = false;  ///< 接触带太稀疏，无法可信判定（如球栅切点）。
    std::size_t padsTotal = 0;  ///< 参与判定的焊盘数。
    std::size_t padsTouched = 0;  ///< 当前朝向下被接触带触及的焊盘数。
    int altDeg = 0;  ///< 最优替代轴向朝向 ΔROTZ（90/180/270）；无更优为 0。
    std::size_t altTouched = 0;  ///< 替代朝向下的触及数。
    int altVariants = 0;  ///< 达到该触及数的替代朝向个数；>1 意味着朝向不唯一。
};

/**
 * @brief XY 自动对位的结果（孔↔脚图案刚体平移的全候选搜索结果）。
 */
struct AltiumXYAlign {
    bool valid = false;  ///< 是否所有脚都落进各自的孔、且每个孔都有脚（完全对齐）。
    QPointF delta;  ///< 放置平移（模型 STEP 坐标系，毫米）：0 表示不动当前放置。
    std::size_t legsTotal = 0;  ///< 板面之下识别出的脚柱数。
    std::size_t legsPlaced = 0;  ///< 最终放置下落进孔空腔的脚柱数。
    std::size_t holesTotal = 0;  ///< 钻孔总数。
    std::size_t holesFilled = 0;  ///< 最终放置下有脚穿过的钻孔数。
    std::size_t bestPairs = 0;  ///< 择优候选的匹配对数（平移门之前）：两轮比的是它，
    std::size_t bestTight = 0;  ///< 其中轴心真重合的对数——门被打回后仍代表本轮识别
        ///< 出的图案质量，否则“被拒的那轮”看起来一无所获。
    bool chordRound = false;  ///< 最终结果来自“实心+弦”轮（两点弦是假设的直径，
        ///< legsTotal 因此可能虚高——读告警时需要这个上下文）。
    QString warning;  ///< 未完全对齐时的逐脚/逐孔说明（含候选平移超 8mm 等）；完全对齐时为空。
};

/**
 * @brief 通孔元件“下降首触”坐面算法（切片 outline 按原始坐标刚体判定进孔空腔）。
 * @details 模型顶点按水平切片分组；元件沿 Z 下降到板面时，切片能通过孔空腔
 *          当且仅当其每个 XY 连通分量的凸包按原始坐标（STEP/放置坐标系，与孔
 *          投影同一坐标系）直接落在某个孔的空腔内——不做质心重定位：不在孔轴
 *          上的宽轮廓（本体底缘环、凸缘、安装耳片）即使形状装得进孔形状也不
 *          算通行，下探即与板面碰撞；脚与孔按同一 origin authored（XY 放置把
 *          网格中心对齐封装原点），脚轴线落在孔轴上；脚弯折只要弯后轮廓仍在
 *          孔空腔内仍通过。板面之下（Z<0）窄碎片的例外分两类。含实心截面的柱
 *          （凸包面积 ≥ 0.2×外接圆）悬垂的唯一通行证是“冲着孔”：柱轴与半径之圆
 *          与某孔空腔相交，且要么延伸 ≥ 板厚（离轴但截面仍盖到孔口的脚端，
 *          偏心 0.70mm 对 Ø1.0 孔），要么轴已在孔空腔内（浅柱：锁脚、尾腿、
 *          耳片，延伸不足板厚但轴在孔腔内）；不对孔的实心柱是本体特征——支撑耳
 *          延伸 2.95mm 却离最近槽腔边界 0.25mm，在自己最低切片触板停住。
 *          其余（无实心截面的采样残片）：凸包平移到孔中心后能装进孔形状的碎片，
 *          若属于某根识别出的脚（柱轴在张脚容差内），只有确实是“穿过板的柱子”
 *          时才不阻塞下降——柱有竖向延伸（跨多个切片），或其最低切片已穿出板的
 *          下表面（Z < −板厚）；单层又留在板厚以内的不是柱子，而是咬在孔周板面
 *          上的搭爪/本体水平台阶（这类卡扣实测只有一层切片，深 −0.40mm 量级），
 *          在自己平面触板停住。不属于任何脚的碎片按整层合起来判：联合凸包面积
 *          超过最大孔空腔面积三倍时这一层根本没有孔能装下它——本体底缘触板
 *          （壳体角点在 −2.50mm 层铺开 6×14mm，是最大孔的 4.9 倍）；该联合判定
 *          只在板面以下两倍板厚以内生效，更深处是坐好后悬在板背面的脚端/卡爪
 *          （张开的脚尖可深至 −10.5mm）；零星一两点的采样（联合面积为 0）
 *          继续放行，本体真正的支承面由更浅处的稠密切片给出。装不进孔的
 *          宽碎片（凸缘的宽弦、球头、安装耳片）一律是碰撞，不参与
 *          该例外——约束下降的是与孔空腔不相容的轮廓（本体、凸缘）。分量分组
 *          阈值几何推导：
 *          不超过孔间最小间距的一半——相邻孔通道必然分离；宽轮廓的网格弦保持
 *          连通，其凸包超出孔空腔即判触板。切片能通过即进入孔空腔不触板；最先
 *          不能通过的切片触板即停，坐面 = 其 Z，再往下坐没有意义。全部切片可
 *          通过（细针模型）或无可解析顶点时 valid=false，由调用方回退贴板规则。
 */
class AltiumStepSeating final {
public:
    /**
     * @brief 诊断日志开关：环境变量 EKC_SEAT_DEBUG 存在即开启（一次性读取）。
     * @details 开启后 seating/对位输出逐切片明细（[frag]/[leg]/[slice]/[holes]/
     *          [smdchk]/[seating]/[xy]）；[warn] 行不受此开关控制，始终输出。
     */
    static bool debugEnabled();

    /**
     * @brief 解析 STEP 文本中的网格顶点（VERTEX_POINT → CARTESIAN_POINT）。
     * @param stepData STEP 文件内容。
     * @return 顶点列表；超出 outlierLimit 的占位点被忽略。
     */
    static std::vector<AltiumStepPoint> parseStepVertices(const QByteArray& stepData);

    /**
     * @brief 求模型放置的平面投影框架（见 AltiumModelFrame）。
     * @param rotXDeg 绕 X 轴旋转角（度）。
     * @param rotYDeg 绕 Y 轴旋转角（度）。
     * @param rotZDeg 绕 Z 轴旋转角（度）。
     * @return 三轴旋转矩阵 R = Rz·Ry·Rx 的 2×2 左上块。仅当 rotX/rotY 都是 180°
     *         的整数倍时该块完整表达投影（exact=true）；其余角度该块丢掉了 z
     *         分量，exact=false，调用方须放弃平面判定而不是按同一公式使用它。
     */
    static AltiumModelFrame modelFrame(double rotXDeg, double rotYDeg, double rotZDeg);

    /**
     * @brief 计算点集的凸包（单调链算法）。
     * @param points 输入点。
     * @return 逆时针凸包顶点；点数 < 3 时返回原列表。
     */
    static std::vector<QPointF> convexHull(const std::vector<QPointF>& points);

    /**
     * @brief 判定点是否在孔形状内（圆/槽/方，按孔旋转角）。
     */
    static bool pointInHole(const QPointF& point, const AltiumSeatingHole& hole);

    /**
     * @brief 判定切片 outline 按原始坐标能否通过孔形状（圆/槽/方，含旋转；刚体，不重定位）。
     * @param outline 切片顶点集（内部取凸包）。
     * @param hole 孔几何。
     */
    static bool outlineFitsHole(const std::vector<QPointF>& outline, const AltiumSeatingHole& hole);

    /**
     * @brief 计算坐面：下降首触（最低不可通过切片）。
     * @param points 模型顶点（STEP 坐标系，毫米）。
     * @param holes 孔（STEP 坐标系投影，毫米）。
     * @return 有效时 seat = 最先触板的切片 Z；无顶点/全部可通过时 valid=false。
     */
    static AltiumSeatingResult computeSeat(const std::vector<AltiumStepPoint>& points,
                                           const std::vector<AltiumSeatingHole>& holes);

    /**
     * @brief SMD 端子自检：模型底面接触带（z ≤ 最低顶点 + 0.05mm）应触及焊盘。
     * @details 接触带是回流焊端子的着板足迹；四个轴向朝向（ΔROTZ = 0/90/180/270）
     *          各算一次触及数，供调用方判断“换一个朝向就对上了”——那是唯一可证伪
     *          的陈述（存储的 ROTZ 与焊盘图案不符时，全部端子落在同一对棱线上，
     *          当前朝向一个盘都不沾，转正 90°/270° 后全沾）。各朝向都对不上时保持
     *          沉默：底部常常只是壳体塑料缘（一整圈顶点围成环，真触点在更高一个
     *          平面上落在盘上），顶点采样区分不了“缘”与“错位端子”，报出来是噪声。
     *          接触带顶点数少于 max(4, 焊盘数) 时跳过——球栅/切点模型没有可靠的
     *          端子足迹。altVariants 记下达到最优触及数的替代朝向个数：方形图案
     *          下 90° 与 270° 常常并列，此时不存在唯一答案。
     *          结果只用于告警，不改变放置。
     * @param vertices 模型顶点（STEP 坐标系，毫米）。
     * @param frame 模型放置的平面投影框架。
     * @param modelXyMm 模型 XY 平移（毫米，渲染系）。
     * @param pads 焊盘矩形（渲染系，毫米）。
     */
    static AltiumSmdTerminalCheck checkSmdTerminals(const std::vector<AltiumStepPoint>& vertices,
                                                    const AltiumModelFrame& frame,
                                                    const QPointF& modelXyMm,
                                                    const std::vector<AltiumSmdPadRect>& pads);

    /**
     * @brief XY 自动对位：板面之下（Z<0）的脚截面聚成脚柱（实心判定 凸包面积 ≥
     *          0.2×外接圆；稀疏 BREP 的两点弦按直径采样收下——轴心=中点、
     *          半径=半长，半长 <0.05mm（重合顶点，无宽度信息）或超过最大孔半径
     *          （本体长弦）不收；单顶点不收。
     *          质心重叠邻近合并、漂移 ≤0.45mm；代表截面取最靠板面的切片——脚穿过板面
     *          时的截面），对候选平移 δ ∈ {孔 − 脚质心} ∪ {最近孔向量分量中位
     *          数} ∪ {0} 做完全二分匹配（每孔独占一脚；脚落进孔 = 平移后脚轴
     *          落在孔轴上，容差 max(0, 孔半径 − 脚内切半径) + 质心中位数的网格
     *          抖动容差 0.15mm——扁平引脚按宽度穿圆孔；脚比孔宽（过盈）时横向
     *          余量取 0，只有轴心重合才算落进孔：1.0mm 刀形脚穿 Ø0.5 孔
     *          容差本为负，任何平移都算不出覆盖，元件永远留在错位上），选覆盖
     *          最多的方案（同覆盖取最小 |δ|；已对齐时 δ=0 胜出，均匀库不动）。
     *          候选含两套：脚↔孔心（authoring 约定）与脚↔孔轴投影（槽的自由度）；
     *          同 pairs/tight/轴向残差时取**更接近孔心**的平移——槽的轴向自由度
     *          属于 seating（脚可以贴在槽内任何处），不属于放置（模型按孔中心
     *          authored，沿轴滑移会把本体特征拽偏：实测滑 0.65mm 后元件
     *          吊起 1.756mm）。
     *          |δ| < 0.05mm 的候选不进入择优——那是网格噪声在中位数上的残留，
     *          不足以记一次移动。
     *          择优只在“匹配对数不少于最大值−1”的候选中进行，按 轴心真重合对数
     *          (tight) → 对数 → 平均残差 → |δ| 取优：多一对偶然贴合不值 0.19mm 的
     *          整体错位（实测：δ.y=−3.203 匹配 16 对但 14 根脚挂 0.242mm 残差，
     *          δ.y=−3.438 匹配 15 对而平均 0.050）。
     *          只有把多数“较小图案”落进对方图案、且孔图案过半被填满的平移才移动
     *          放置（≥ ⌈孔数/2⌉、且至少 2 对；min(脚数,孔数) 项恒不大于孔数项，仅为形式对称）：脚远多于孔
     *          的元件（电位器/RJ45/IDC）按脚数取多数永远不够，而孔已被填满却是
     *          确凿的错位；只看脚图案会把“脚只是孔图案的子集”误对齐（4 脚 10 孔的
     *          RJ45：模型只采到一排 4 针，整排套进两排孔的下排，4/4 脚却只
     *          填 4/10 孔，把本来居中的放置挪开 0.435mm）。全部脚落进孔
     *          （≥2 根）的平移不受 8mm 上限（确凿图案重合，authoring 错位本身可达
     *          9.7mm 量级），上限只约束部分覆盖的平移（超 8mm 视为数据异常不动）。
     *          valid 要求所有脚进孔、所有孔有脚，且没有过盈配合——轴心对齐但
     *          截面宽于孔的脚如实告警（“cross-section … > hole … (axis aligned,
     *          interference fit)”）；其余未对齐项逐脚（偏轴距离）逐孔（无脚）
     *          列出。
     *
     *          两点弦判据分两轮：先用纯实心判据，再用“实心 + 弦”。择优序为①“本轮
     *          认出的脚有没有全部落进孔”（自证完整）②落进孔的脚数③平移更小者
     *          （同样可信就别多搬）④脚柱数（诊断更实），全平取实心轮。只看脚数会出错：4 脚 10 孔
     *          的变压器案例里弦轮把安装凸缘也算成脚（32 根），δ=0 时其中 6 根正好压在孔轴上，
     *          “6 > 4”就推翻了实心轮 4/4 全进的确凿对齐（4 个信号孔反而空了）。
     *          弦会把本体卡爪、盘缘弧、凸缘算成脚（脚柱数从 3 涨到 14），
     *          无条件采用就永远凑不齐“全部脚进孔”，8mm 上限重新
     *          咬住大错位、把本来正确的放置推回原位；反过来 DC 座、连接器、
     *          RJ45、SIM 座的脚在导出网格里塌成两点弦，实心轮认不出（legs=0/0），
     *          元件只能靠基准放置规则——它对三角孔图案是错的。两轮取优既救这些，
     *          又不动那些。
     * @param points 模型顶点（STEP 坐标系，毫米）。
     * @param holes 孔（STEP 坐标系投影，毫米，按当前放置）。
     * @return delta/warning：见上述规则；识别不出脚柱时 legsTotal=0 并告警。
     */
    static AltiumXYAlign computeXYDelta(const std::vector<AltiumStepPoint>& points,
                                        const std::vector<AltiumSeatingHole>& holes);
};

}  // namespace EasyKiConverter
