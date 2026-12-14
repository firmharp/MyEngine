// 文件职责：声明 SSAO 绘制通道，管理相机预绘制、环境遮蔽估算和深度感知滤波。

#pragma once

#include <MyEngine/Renderer/Shader.h>

#include <memory>
#include <span>

namespace MyEngine {

    class Framebuffer;
    class RenderSnapshot;

    class SSAOPass final
    {
    public:
        explicit SSAOPass(const std::filesystem::path& shaders);
        ~SSAOPass();
        SSAOPass(const SSAOPass&) = delete;
        SSAOPass& operator=(const SSAOPass&) = delete;

        // 输出由此通道持有，供这一帧的场景着色和 UI 预览使用。
        [[nodiscard]] const Framebuffer& Render(const RenderSnapshot& snapshot, int width, int height,
            std::span<const std::size_t> visibleItems);

    private:
        void Resize(int width, int height);

        Shader m_Geometry;
        Shader m_Evaluate;
        Shader m_Blur;
        unsigned int m_VertexArray = 0;
        std::unique_ptr<Framebuffer> m_DepthNormals;
        std::unique_ptr<Framebuffer> m_RawAO;
        std::unique_ptr<Framebuffer> m_FilteredAO;
    };

} // namespace MyEngine
