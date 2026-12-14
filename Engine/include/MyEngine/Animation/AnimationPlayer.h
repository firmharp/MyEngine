// 文件职责：维护一个实体或预览窗口的动画时钟、播放模式和姿势过渡。
// Model 只读共享；播放器不依赖场景、物理或编辑器。
#pragma once

#include <MyEngine/Animation/Animator.h>

namespace MyEngine {

    class AnimationPlayer final
    {
    public:
        // 换资产或解绑会清空状态；绑定同一资产不会重置进度。
        void Bind(std::shared_ptr<const Model> model);
        // 重复选择同一片段不会重播；需要重新开始时使用 Seek(0)。
        void Play(std::size_t clipIndex, bool loop = true, double blendSeconds = 0.0);
        // 精确查看一个时刻（可以停在最后一帧），并清除当前过渡。
        void Seek(double seconds);
        // 片段时钟按倍速推进，过渡仍以实际秒计；外部进度可覆盖目标片段时钟。
        void Update(double deltaSeconds, std::optional<float> normalizedTime = std::nullopt, double speed = 1.0);

        [[nodiscard]] bool HasClip() const { return m_HasClip; }
        [[nodiscard]] bool Finished() const;
        [[nodiscard]] const AnimationPlayback& Playback() const { return m_Playback; }

    private:
        void SamplePose();
        AnimationPlayback m_Playback{};
        bool m_HasClip = false;
        bool m_Loop = true;
        bool m_SourceLoops = true;
        bool m_ExternallyDriven = false;
        double m_Speed = 1.0;
        double m_SourceSpeed = 1.0;
    };

} // namespace MyEngine
