// 文件职责：从线性 HDR 场景中提取高亮并模糊，生成供色调映射合成的光晕纹理。

#include <MyEngine/Renderer/BloomPass.h>
#include "OpenGLFullscreenState.h"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace MyEngine {

    BloomPass::BloomPass(const std::filesystem::path& shaders)
        : m_Extract(shaders / "tonemap.vert", shaders / "bloom_extract.frag"),
          m_Blur(shaders / "tonemap.vert", shaders / "bloom_blur.frag")
    {
        glGenVertexArrays(1, &m_VertexArray);
        if (m_VertexArray == 0)
            throw std::runtime_error("Cannot create Bloom vertex array");
    }

    BloomPass::~BloomPass()
    {
        glDeleteVertexArrays(1, &m_VertexArray);
    }

    void BloomPass::Resize(int width, int height)
    {
        if (m_Bright && m_Bright->Width() == width && m_Bright->Height() == height)
            return;

        constexpr FramebufferOptions options{
            .ColorFormat = FramebufferColorFormat::RGBA16F, .EnablePicking = false, .EnableDepth = false};
        auto bright = std::make_unique<Framebuffer>(width, height, options);
        auto temporary = std::make_unique<Framebuffer>(width, height, options);
        m_Bright = std::move(bright);
        m_Temporary = std::move(temporary);
    }

    const Framebuffer* BloomPass::Render(const Framebuffer& source, const BloomSettings& settings)
    {
        if (!settings.Enabled || settings.Intensity == 0.0F)
            return nullptr;

        if (&source == m_Bright.get() || &source == m_Temporary.get() ||
            !std::isfinite(settings.Intensity) || settings.Intensity < 0.0F ||
            !std::isfinite(settings.Threshold) || settings.Threshold < 0.0F ||
            !std::isfinite(settings.SoftKnee) || settings.SoftKnee < 0.0F || settings.SoftKnee > 1.0F ||
            !std::isfinite(settings.Radius) || settings.Radius < 0.0F)
            throw std::invalid_argument("Bloom needs a separate source and valid filter settings");

        // 半尺寸向上取整，保证奇数宽高的最后一行与列也参与提取。
        Resize(source.Width() / 2 + source.Width() % 2, source.Height() / 2 + source.Height() % 2);
        const FullscreenState state;

        m_Extract.Bind();
        m_Extract.SetInt("u_Source", 0);
        m_Extract.SetFloat("u_Threshold", settings.Threshold);
        m_Extract.SetFloat("u_Knee", settings.Threshold * settings.SoftKnee);
        FullscreenState::BindTexture(0, source.ColorTextureID());
        FullscreenState::Draw(*m_Bright, m_VertexArray);

        m_Blur.Bind();
        m_Blur.SetInt("u_Source", 0);
        m_Blur.SetFloat("u_Radius", settings.Radius);
        m_Blur.SetInt("u_Horizontal", 1);
        FullscreenState::BindTexture(0, m_Bright->ColorTextureID());
        FullscreenState::Draw(*m_Temporary, m_VertexArray);

        m_Blur.SetInt("u_Horizontal", 0);
        FullscreenState::BindTexture(0, m_Temporary->ColorTextureID());
        FullscreenState::Draw(*m_Bright, m_VertexArray);
        return m_Bright.get();
    }

} // namespace MyEngine
