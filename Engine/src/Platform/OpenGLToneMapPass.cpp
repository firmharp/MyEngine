// 文件职责：执行全屏三角形后处理，将 HDR 颜色按曝光映射到可显示的 sRGB 颜色。
// 管理后处理绘制资源，并保存和恢复相关 OpenGL 状态，避免影响场景和 UI 的后续绘制。

#include <MyEngine/Renderer/ToneMapPass.h>
#include "OpenGLFullscreenState.h"

#include <cmath>
#include <stdexcept>

namespace MyEngine {

    ToneMapPass::ToneMapPass(const std::filesystem::path& vertexPath, const std::filesystem::path& fragmentPath)
        : m_Shader(vertexPath, fragmentPath)
    {
        // 顶点 Shader 通过 gl_VertexID 生成三角形，Core Profile 仍要求绑定 VAO。
        glGenVertexArrays(1, &m_VertexArray);
        if (m_VertexArray == 0)
            throw std::runtime_error("Cannot create tone map vertex array");
    }

    ToneMapPass::~ToneMapPass()
    {
        glDeleteVertexArrays(1, &m_VertexArray);
    }

    void ToneMapPass::Render(const Framebuffer& source, Framebuffer& destination, float exposureEV,
        const Framebuffer* bloom, float bloomIntensity) const
    {
        if (&source == &destination || bloom == &destination || !std::isfinite(exposureEV) ||
            exposureEV < -16.0F || exposureEV > 16.0F || !std::isfinite(bloomIntensity) || bloomIntensity < 0.0F)
            throw std::invalid_argument("Tone mapping needs a separate output and valid exposure and Bloom settings");

        const bool useBloom = bloom && bloomIntensity > 0.0F;
        const FullscreenState state(useBloom);
        m_Shader.Bind();
        m_Shader.SetInt("u_HDRColor", 0);
        m_Shader.SetInt("u_BloomColor", 1);
        m_Shader.SetInt("u_UseBloom", useBloom ? 1 : 0);
        m_Shader.SetFloat("u_BloomIntensity", bloomIntensity);
        m_Shader.SetFloat("u_ExposureEV", exposureEV);
        FullscreenState::BindTexture(0, source.ColorTextureID());
        if (useBloom)
            FullscreenState::BindTexture(1, bloom->ColorTextureID());
        FullscreenState::Draw(destination, m_VertexArray);
    }

} // namespace MyEngine
