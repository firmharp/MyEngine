// 文件职责：采样和混合局部动画姿势，计算子网格蒙皮矩阵和保守包围盒。
#include <MyEngine/Animation/Animator.h> // 引入动画数据结构及本文件实现的函数声明。
#include <MyEngine/Renderer/Model.h> // 读取模型的骨架节点、子网格及包围盒需要完整的 Model 定义。

#include <algorithm> // 提供 std::upper_bound，用二分查找定位关键帧。
#include <limits> // 提供 float 的最大有限值，用于初始化空包围盒。
#include <stdexcept> // 提供 std::invalid_argument，用于报告输入姿势与模型不匹配。
#include <glm/gtc/matrix_transform.hpp> // 提供 translate 和 scale 等矩阵构造函数。

namespace MyEngine { // 本文件公开的动画函数属于 MyEngine。
namespace { // 匿名命名空间让下面的辅助函数只在本文件可见。

    glm::vec3 MixVector(glm::vec3 a, glm::vec3 b, float t) { return glm::mix(a, b, t); } // 逐分量做 a × (1-t) + b × t，用于位移和缩放。
    glm::quat MixRotation(glm::quat a, glm::quat b, float t) // 接收两个四元数和权重 t，返回两者之间的旋转。
    { // 进入四元数插值函数。
        return glm::normalize(glm::slerp(a, b, t)); // 球面插值走较短旋转路径，再归一化以维持单位四元数。
    } // 结束旋转插值。

    template<typename T, typename Interpolate> // T 是关键帧值的类型；Interpolate 是针对该类型的插值函数类型。
    T Sample(const std::vector<AnimationKey<T>>& keys, double time, Interpolate interpolate) // 给定一条非空轨道和采样时间，求它在这一时刻的值。
    { // 进入单轨道的关键帧采样。
        const auto right = std::upper_bound(keys.begin(), keys.end(), time, // 在按时间排序的轨道中找第一帧严格晚于 time 的关键帧。
            [](double seconds, const auto& key) { return seconds < key.Seconds; }); // 比较器只比较时间，不关心关键帧存的是向量还是四元数。
        if (right == keys.begin()) return keys.front().Value; // 没有更早的关键帧，直接采用第一帧的值。
        if (right == keys.end()) return keys.back().Value; // 没有更晚的关键帧，直接采用最后一帧的值。
        const auto& left = *(right - 1); // 否则取右关键帧前面的一帧作为左端点。
        const float fraction = static_cast<float>((time - left.Seconds) / (right->Seconds - left.Seconds)); // 把采样时刻换算成该段进度：左帧为 0，右帧为 1。
        return interpolate(left.Value, right->Value, fraction); // 调用传入的插值函数，返回左右关键帧之间的结果。
    } // 结束轨道采样。

    void IncludeBounds(ModelBounds& target, const ModelBounds& local, const glm::mat4& matrix) // 把局部 AABB 变换到目标空间，并合并进已有包围盒。
    { // 进入包围盒合并函数。
        for (int corner = 0; corner < 8; ++corner) // 遍历三维盒子的八个角点，不能只变换最小和最大两个点。
        { // 每次循环用 corner 的三个位决定三个轴上的坐标。
            const glm::vec4 point((corner & 1) ? local.Max.x : local.Min.x, // 最低位决定 X 取最大值还是最小值。
                (corner & 2) ? local.Max.y : local.Min.y, // 第二位决定 Y 取最大值还是最小值。
                (corner & 4) ? local.Max.z : local.Min.z, 1.0F); // 第三位决定 Z；齐次坐标 w=1 使矩阵平移也作用到角点。
            const glm::vec3 transformed(matrix * point); // 变换角点，再取 xyz；这里是仿射变换，不做透视除法。
            target.Min = glm::min(target.Min, transformed); // 逐轴更新包围盒的最小坐标。
            target.Max = glm::max(target.Max, transformed); // 逐轴更新包围盒的最大坐标。
        } // 当前角点已合并，继续处理下一个。
    } // 八个角点都已计入目标包围盒。

} // namespace

    LocalAnimationPose SampleLocalPose(const Model& model, const AnimationClip* clip, double seconds) // 采样某个片段的某一时刻，只求每个节点相对父节点的局部姿势。
    { // 进入片段采样；这一阶段还不需要沿骨架层级求矩阵。
        LocalAnimationPose localPose(model.Nodes().size()); // 给每个节点预留一个可选项，初始为空，表示使用模型默认姿势。
        if (clip) // 有指定片段时才读取轨道；空指针保留全部默认姿势。
        { // 进入片段轨道采样。
            for (const auto& track : clip->Tracks) // 逐条处理片段中实际有动画的节点。
            { // 为当前节点采样位移、旋转和缩放三个通道。
                localPose[track.Node] = LocalAnimationTransform{ // 把采样结果写入该轨道对应的节点编号，而不是轨道顺序。
                    Sample(track.Position, seconds, MixVector), // 位移通道在线性空间内插值。
                    Sample(track.Rotation, seconds, MixRotation), // 旋转通道使用归一化的四元数球面插值。
                    Sample(track.Scale, seconds, MixVector)}; // 缩放通道逐轴线性插值，组成完整的局部 TRS。
            } // 当前轨道已采样。
        } // 所有有轨道的节点都已采样，其他节点仍为空。
        return localPose; // 返回按节点编号排列的局部姿势。
    } // 结束局部姿势采样。

    LocalAnimationPose BlendLocalPoses(const Model& model, const LocalAnimationPose& source, // source 是淡出的旧姿势，按只读引用传入。
        LocalAnimationPose target, float alpha) // target 按值传入会被写成结果；alpha 是目标姿势所占的权重。
    { // 进入逐节点混合。
        if (source.size() != model.Nodes().size() || target.size() != model.Nodes().size()) // 两套姿势都应为模型的每个节点提供一个槽位。
            throw std::invalid_argument("Animation poses must match the model's node count."); // 长度不符时中止，避免索引越界或错配节点。
        if (alpha <= 0.0F) return source; // 目标权重为零时直接返回旧姿势，保留其中的空项。
        if (alpha >= 1.0F) return target; // 目标权重为一时直接返回新姿势，不再做插值。
        for (std::size_t i = 0; i < target.size(); ++i) // 中间权重下，按同一骨架节点进行配对。
        { // 处理第 i 个节点的两套姿势。
            // 两边均无轨道时，保留原始默认矩阵，不需要分解后重组。
            if (!source[i] && !target[i]) continue; // 两边都没有动画时保持空项，后续直接使用原始默认矩阵。
            const auto& defaults = model.Nodes()[i].DefaultTRS; // 读取模型的默认位移、旋转和缩放，供单侧缺少轨道时使用。
            const auto& a = source[i] ? *source[i] : defaults; // 源片段有该节点的姿势就用它，否则用默认 TRS。
            const auto& b = target[i] ? *target[i] : defaults; // 目标片段同理，防止没有轨道的节点突然移到原点。
            target[i] = LocalAnimationTransform{ // 复用 target 的当前槽位，保存这个节点的混合结果。
                MixVector(a.Translation, b.Translation, alpha), // 按 alpha 混合相对父节点的位移。
                MixRotation(a.Rotation, b.Rotation, alpha), // 按 alpha 混合相对父节点的旋转，不逐项平均矩阵。
                MixVector(a.Scale, b.Scale, alpha)}; // 按 alpha 混合缩放，完成当前节点。
        } // 当前节点已混合，继续下一个节点。
        return target; // 返回写好的整套局部姿势。
    } // 结束局部姿势混合。

    AnimationPose BuildAnimationPose(const Model& model, const LocalAnimationPose& localPose) // 从采样或混合好的局部姿势构造供渲染使用的数据。
    { // 进入骨骼层级求值。
        if (localPose.size() != model.Nodes().size()) // 检查局部姿势与模型的节点数是否一致。
            throw std::invalid_argument("Animation pose must match the model's node count."); // 不一致时立即报错，避免访问错误的节点。
        if (model.Nodes().empty()) // 没有骨架节点的模型不需要计算骨骼层级。
            return {{}, {model.BoundsMin(), model.BoundsMax()}}; // 返回空的子网格姿势列表，并沿用模型原有的包围盒。

        std::vector<glm::mat4> transforms; // 存放每个节点相对于模型原点的矩阵，不包含场景实体变换。
        transforms.reserve(model.Nodes().size()); // 一次预留足够容量，避免逐个加入节点时反复扩容。
        // 先混合局部姿势，再沿父子层级计算模型空间变换；最终蒙皮矩阵不参与混合。
        for (std::size_t i = 0; i < localPose.size(); ++i) // 节点按导入顺序处理，父节点先于子节点计算。
        { // 开始计算第 i 个节点的局部与模型空间变换。
            const auto& node = model.Nodes()[i]; // 读取节点元数据，包括父节点编号和默认局部矩阵。
            glm::mat4 local = node.DefaultLocal; // 先采用模型原始的默认矩阵，保留未被动画覆盖的变换。
            if (localPose[i]) // 只有这个节点存在已采样的局部姿势才重新组装矩阵。
            { // 进入 TRS 到局部矩阵的转换。
                const auto& trs = *localPose[i]; // 取出局部位移、四元数旋转和缩放。
                local = glm::translate(glm::mat4(1.0F), trs.Translation) * glm::mat4_cast(trs.Rotation) * // 用 T × R × S 组装矩阵，四元数先转换成旋转矩阵。
                    glm::scale(glm::mat4(1.0F), trs.Scale); // 右侧是缩放矩阵；作用到列向量时先缩放、再旋转、最后平移。
            } // 局部矩阵准备完成。
            transforms.push_back(node.Parent == NoAnimationNode ? local : transforms[node.Parent] * local); // 根节点直接用局部矩阵；子节点用父矩阵乘本节点局部矩阵。
        } // 所有节点矩阵按原节点编号保存在 transforms 中。

        const float limit = std::numeric_limits<float>::max(); // 用可表示的最大 float 为即将扩张的包围盒提供初值。
        AnimationPose pose{{}, {glm::vec3(limit), glm::vec3(-limit)}}; // 把 Min 初始化为极大值、Max 为极小值，等第一个角点填入。
        pose.Parts.reserve(model.Parts().size()); // 预留每个子网格对应的一份输出姿势。
        for (const auto& part : model.Parts()) // 按模型的子网格顺序生成姿势，保持渲染时索引一致。
        { // 开始准备当前子网格的绘制数据。
            auto& evaluated = pose.Parts.emplace_back(); // 新建输出项；其 MeshToAsset 默认是单位矩阵。
            if (part.Node != NoAnimationNode) evaluated.MeshToAsset = transforms[part.Node]; // 若子网格挂在骨架节点上，使用该节点的模型空间矩阵。
            IncludeBounds(pose.Bounds, part.LocalBounds, evaluated.MeshToAsset); // 把按节点矩阵变换后的网格包围盒也纳入总范围。
            evaluated.JointMatrices.reserve(part.Joints.size()); // 为这个子网格使用的关节预留蒙皮矩阵容量。
            for (const auto& joint : part.Joints) // 按本子网格的关节列表顺序生成矩阵，匹配顶点上的关节索引。
            { // 开始处理当前关节。
                const auto& matrix = evaluated.JointMatrices.emplace_back(transforms[joint.Node] * joint.InverseBind); // 先用逆绑定矩阵把顶点转到关节绑定空间，再用当前关节矩阵变换。
                // 非负归一化权重使蒙皮顶点落在各变换后包围盒的并集范围内。
                IncludeBounds(pose.Bounds, part.LocalBounds, matrix); // 并入这个关节变换后的盒子，保守包住受该关节影响的顶点。
            } // 当前关节的矩阵和包围盒贡献已记下。
        } // 所有子网格的姿势和整体包围盒均已生成。
        return pose; // 返回子网格蒙皮矩阵及其保守包围盒。
    } // 结束渲染姿势构建。

    AnimationPose EvaluatePose(const Model& model, const AnimationClip* clip, double seconds) // 便捷入口：按指定片段和秒数直接求最终姿势，不维护播放时钟。
    { // 进入一次性求姿势流程。
        return BuildAnimationPose(model, SampleLocalPose(model, clip, seconds)); // 先采样局部姿势，再计算模型空间矩阵和子网格蒙皮数据。
    } // 结束这次独立采样。

} // namespace MyEngine
