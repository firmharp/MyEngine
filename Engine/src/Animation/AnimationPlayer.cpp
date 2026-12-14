// 文件职责：推进片段时钟，混合局部骨骼姿势并输出蒙皮矩阵。
#include <MyEngine/Animation/AnimationPlayer.h> // 引入通用播放器接口及它用到的动画状态类型。
#include <MyEngine/Renderer/Model.h> // 获取 Model 的完整定义，以便读取模型的动画片段。

#include <algorithm> // 提供 std::min 和 std::clamp，用于限制时间和混合进度。
#include <cmath> // 提供 isfinite 和 fmod，用于验证输入以及循环取余。
#include <stdexcept> // 提供参数和索引不合法时抛出的标准异常。
#include <utility> // 提供 std::move，用于转移资源或姿势的所有权。

namespace MyEngine { // 播放器实现放在 MyEngine 命名空间内。
namespace { // 匿名命名空间里的时间辅助函数只供本文件使用。

    double PlayableDuration(const AnimationClip& clip) // 统一获取可播放的时长，避免后续用非法时长计算。
    { // 开始检查片段时长。
        return std::isfinite(clip.Duration) && clip.Duration > 0.0 ? clip.Duration : 0.0; // 只接受有限正数；其余情况按时长为 0 处理。
    } // 结束时长检查。

    double AdvanceClip(const AnimationClip& clip, double current, double elapsed, bool loop) // 根据当前秒数、经过时间和循环模式算出新的片段时间。
    { // 开始推进单个片段的时钟。
        const double duration = PlayableDuration(clip); // 先取得经过检查的片段时长。
        if (duration == 0.0) return 0.0; // 零时长没有可推进的区间，也不能作为取余的除数。
        return loop ? std::fmod(current + std::fmod(elapsed, duration), duration) // 循环时先去掉经过时间里的整圈，再把结果折回片段内。
                    : std::min(current + elapsed, duration); // 非循环时在片段末尾停住，不跳回开头。
    } // 结束单片段时间计算。

} // namespace

    void AnimationPlayer::Bind(std::shared_ptr<const Model> model) // 绑定一个只读的共享模型资产；传空指针表示解绑。
    { // 开始处理资产切换。
        if (m_Playback.Asset == model) return; // 资产没变就保留时钟和姿势，避免每帧重复绑定导致重播。
        m_Playback = {}; // 换模型时清掉上一个模型的姿势、时间和过渡。
        m_Playback.Asset = std::move(model); // 接管传入的共享引用，不复制模型本身。
        m_HasClip = false; // 只完成绑定，还没有选定要播的片段。
        m_Loop = m_SourceLoops = true; // 把目标片段和过渡来源的默认模式都重置为循环。
        m_ExternallyDriven = false; // 清除上一模型留下的外部时间驱动标记。
        m_Speed = m_SourceSpeed = 1.0; // 新资产不沿用原片段的倍速。
    } // 结束绑定。

    void AnimationPlayer::Play(std::size_t clipIndex, bool loop, double blendSeconds) // 选择片段和循环模式；blendSeconds 指定切换的混合时长。
    { // 开始处理播放请求。
        if (!m_Playback.Asset || clipIndex >= m_Playback.Asset->Clips().size()) // 必须先绑定模型，且编号不能超出该模型的片段列表。
            throw std::out_of_range("Animation clip index is not valid for the bound model."); // 无有效片段时报告索引错误，不访问列表。
        if (!std::isfinite(blendSeconds) || blendSeconds < 0.0) // 混合时长只能是有限的非负秒数；0 表示硬切。
            throw std::invalid_argument("Animation transition duration must be finite and nonnegative."); // 拒绝负数、无穷大和 NaN，避免混合进度计算出错。
        if (m_HasClip && m_Playback.ClipIndex == clipIndex) // 重复请求当前片段，只更新播放模式。
        { // 进入不重启片段的分支。
            m_Loop = loop; // 可以改成循环或单播，但不重置已经播过的时间。
            return; // 保留当前姿势和正在运行的过渡，直接退出。
        } // 同片段请求处理结束。

        std::optional<AnimationTransition> transition; // 先假定不混合，只有满足条件时才填这个可选过渡。
        if (m_HasClip && blendSeconds > 0.0) // 已有片段且要求正时长时，才有旧姿势可以淡出。
        { // 准备记录旧片段作为过渡来源。
            transition = AnimationTransition{m_Playback.ClipIndex, m_Playback.Seconds, 0.0, blendSeconds, {}}; // 记下旧片段编号和时刻；过渡自身从第 0 秒开始。
            // 过渡被打断，或源片段由外部进度驱动时，冻结实际显示的局部姿势。
            if (m_Playback.Transition || m_ExternallyDriven) // 若旧姿势已经在混合，或由外部进度控制，就不能简单重播旧轨道。
                transition->InterruptedPose = std::make_shared<LocalAnimationPose>(m_Playback.LocalPose); // 复制上一帧实际显示的局部姿势，作为这次过渡的固定起点。
        } // 过渡来源已准备好。

        m_SourceLoops = m_Loop; // 保存旧片段的循环规则，淡出时仍按旧规则走。
        m_SourceSpeed = m_Speed; // 淡出的片段也保留自己的播放速度。
        m_Loop = loop; // 记录新片段的循环规则。
        m_ExternallyDriven = false; // 当前请求还没提交外部进度，新片段先使用普通时钟。
        m_HasClip = true; // 标记播放器已有活动片段。
        m_Playback.ClipIndex = clipIndex; // 切换当前的目标片段编号。
        m_Playback.Seconds = 0.0; // 新片段从第 0 秒起步，旧播放时刻已保存在过渡中。
        m_Playback.Transition = std::move(transition); // 把准备好的过渡移入当前播放记录；为空则表示硬切。
        // 混合从权重 0 开始，保留显示姿势；硬切则立即采样新片段。
        if (!m_Playback.Transition) SamplePose(); // 没过渡时立刻生成新片段首帧；有过渡时保留上一帧的姿势。
    } // 结束片段切换。

    void AnimationPlayer::Seek(double seconds) // 把当前片段跳到指定秒数，供预览时间轴或重播使用。
    { // 开始处理定位请求。
        if (!m_HasClip) return; // 没有选定片段时无可定位的轨道。
        if (!std::isfinite(seconds)) // 定位时间不能是 NaN 或无穷大。
            throw std::invalid_argument("Animation seek time must be finite."); // 无效时间报错，不改变当前播放位置。
        const auto& clip = m_Playback.Asset->Clips()[m_Playback.ClipIndex]; // 读取当前片段，确定可以跳转的时间范围。
        m_Playback.Seconds = std::clamp(seconds, 0.0, PlayableDuration(clip)); // 把时间限制在 0 到片段末尾之间；循环模式也允许查看最后一帧。
        m_Playback.Transition.reset(); // 清除旧过渡，定位后只显示目标片段的姿势。
        m_ExternallyDriven = false; // 本次是手动跳转，不继续使用上次的外部进度驱动。
        SamplePose(); // 立即更新蒙皮姿势，即使当前处于暂停。
    } // 结束定位。

    void AnimationPlayer::Update(double deltaSeconds, std::optional<float> normalizedTime, double speed) // 更新一帧；倍速只影响片段时间。
    { // 开始推进播放与混合。
        if (!m_HasClip) return; // 没有活动片段时不用采样或计时。
        if (!std::isfinite(deltaSeconds) || deltaSeconds < 0.0 || // 帧间隔必须是有限的非负数。
            (normalizedTime && !std::isfinite(*normalizedTime)) || // 如果提供了外部进度，也要求这个值有限。
            !std::isfinite(speed) || speed <= 0.0 || !std::isfinite(deltaSeconds * speed)) // 不接受无效倍速或溢出的片段增量。
            throw std::invalid_argument("Invalid animation playback time."); // 拒绝无效时间，避免 NaN 进入骨骼矩阵。

        const auto& clips = m_Playback.Asset->Clips(); // 从只读模型取得片段列表。
        const auto& clip = clips[m_Playback.ClipIndex]; // 用已验证的片段编号取出本帧目标。
        m_ExternallyDriven = normalizedTime.has_value(); // 记下当前时钟是否来自外部，供切片段时决定要不要冻结姿势。
        m_Speed = speed; // 记录本片段的速度，以便未来成为过渡来源。
        double seconds = m_Playback.Seconds; // 先沿用上一帧的播放时间。
        if (normalizedTime) // 若有外部进度，就不用本帧时长推进目标片段。
            seconds = PlayableDuration(clip) * std::clamp(*normalizedTime, 0.0F, 1.0F); // 把外部进度夹在 0～1，再换算成片段的绝对秒数。
        else if (deltaSeconds > 0.0) // 没有外部进度且时间前进了，才走普通播放计时。
            seconds = AdvanceClip(clip, seconds, deltaSeconds * m_Speed, m_Loop); // 按目标片段的循环设置和倍速推进时间。
        if (seconds == m_Playback.Seconds && (!m_Playback.Transition || deltaSeconds == 0.0)) return; // 目标时间没变且没有需要推进的混合时，可复用已算好的姿势。

        m_Playback.Seconds = seconds; // 保存目标片段的新播放时间。
        auto& transition = m_Playback.Transition; // 取可选过渡的引用，直接更新播放记录。
        if (transition) // 只有两段动画正在混合时才处理过渡时钟。
        { // 进入过渡更新。
            transition->Elapsed += deltaSeconds; // 混合进度始终按帧时间走，不取决于目标片段如何计时。
            if (transition->Elapsed >= transition->Duration) // 检查过去的时间是否已达到设定的混合时长。
                transition.reset(); // 混合结束：丢弃旧片段，接下来只采样目标片段。
            else if (!transition->InterruptedPose && deltaSeconds > 0.0) // 未结束且来源不是冻结快照时，旧片段也可继续播放。
                transition->SourceSeconds = AdvanceClip(clips[transition->SourceClipIndex], transition->SourceSeconds, // 用旧片段自身的编号和时间更新淡出动作。
                    deltaSeconds * m_SourceSpeed, m_SourceLoops); // 旧片段沿用原来的倍速和循环模式。
        } // 过渡状态已更新或被清除。
        SamplePose(); // 使用更新后的播放时间与权重重算当前姿势。
    } // 结束这一帧的更新时间与采样。

    bool AnimationPlayer::Finished() const // 查询单次动作是否结束，例如落地动画是否播完。
    { // 开始读取完成状态，不修改播放器。
        return m_HasClip && !m_Loop && // 没有片段或仍在循环时，不报告完成。
            m_Playback.Seconds >= PlayableDuration(m_Playback.Asset->Clips()[m_Playback.ClipIndex]); // 单次片段的时间到达末尾就报告已完成。
    } // 结束完成状态查询。

    void AnimationPlayer::SamplePose() // 求出当前应该显示的局部姿势与最终蒙皮矩阵。
    { // 开始采样，此处只由已有活动片段的内部路径调用。
        const auto& asset = *m_Playback.Asset; // 通过共享引用读取绑定的模型，不修改资源。
        const auto& clips = asset.Clips(); // 读取资产中的片段列表。
        auto local = SampleLocalPose(asset, &clips[m_Playback.ClipIndex], m_Playback.Seconds); // 先采样目标片段当前时刻的局部姿势。
        if (const auto& transition = m_Playback.Transition) // 只有过渡存在时才需要准备并混入源姿势。
        { // 进入局部姿势混合。
            // 混合权重取决于过渡时钟，不是任一片段的播放秒数。
            const float u = static_cast<float>(std::clamp(transition->Elapsed / transition->Duration, 0.0, 1.0)); // 过渡经过时间除以总时长，得到夹在 0～1 的进度。
            const float alpha = u * u * (3.0F - 2.0F * u); // 用 smoothstep 让混合权重在两端增速较慢。
            if (transition->InterruptedPose) // 若有冻结快照，直接用这套已显示过的旧姿势。
                local = BlendLocalPoses(asset, *transition->InterruptedPose, std::move(local), alpha); // 按 alpha 从冻结姿势混到当前目标姿势。
            else // 普通切换没有快照，源姿势来自仍在淡出的旧片段。
                local = BlendLocalPoses(asset, // 调用 Animator，把旧片段姿势和目标姿势按节点混合。
                    SampleLocalPose(asset, &clips[transition->SourceClipIndex], transition->SourceSeconds), // 用旧片段自己的 SourceSeconds 采样，不使用目标时间。
                    std::move(local), alpha); // 把目标局部姿势移交给混合函数，并传入本帧混合权重。
        } // 混合完成；若没有过渡，local 仍是纯目标姿势。
        // 先混合相对父节点的姿势，再生成 GPU 要用的一套蒙皮矩阵。
        m_Playback.Pose = BuildAnimationPose(asset, local); // 将局部姿势沿骨架层级求值，生成渲染用的矩阵和包围盒。
        m_Playback.LocalPose = std::move(local); // 保留局部结果，供下次过渡突然被打断时使用。
    } // 结束本次姿势采样。

} // namespace MyEngine
