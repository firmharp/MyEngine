// 文件职责：为动画资源维护独立的预览时钟、相机和离屏目标，不依赖场景 Play。
#pragma once

#include <MyEngine/Animation/AnimationPlayer.h>
#include <memory>

namespace MyEngine {
    class Model;
    class SceneRenderer;
    class ToneMapPass;
    class Framebuffer;
}

namespace Sandbox {
    class AnimationPreview final
    {
    public:
        AnimationPreview();
        ~AnimationPreview();
        void Open(std::shared_ptr<const MyEngine::Model> model);
        void Reset();
        void Draw(MyEngine::SceneRenderer& renderer, MyEngine::ToneMapPass& toneMap);
        [[nodiscard]] bool HasRendered() const { return m_Display != nullptr; }

    private:
        MyEngine::AnimationPlayer m_Player;
        std::unique_ptr<MyEngine::Framebuffer> m_HDR;
        std::unique_ptr<MyEngine::Framebuffer> m_Display;
        float m_Speed = 1.0F;
        float m_Yaw = 25.0F;
        bool m_Open = false;
        bool m_Focus = false;
        bool m_Playing = false;
        bool m_Loop = true;
    };
}
