// 文件职责：管理全屏后处理需要的 OpenGL 状态，并在绘制结束时恢复调用方的设置。

#pragma once

#include <MyEngine/Renderer/Framebuffer.h>

#include <glad/gl.h>
#include <array>
#include <cstddef>

namespace MyEngine {

    // Bloom 和色调映射共用。只接管颜色附件 0 以及后处理会用到的纹理单元。
    class FullscreenState final
    {
    public:
        explicit FullscreenState(bool useSecondTexture = false)
            : m_TextureCount(useSecondTexture ? 2 : 1)
        {
            glGetIntegerv(GL_CURRENT_PROGRAM, &m_Program);
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &m_VertexArray);
            glGetIntegerv(GL_ACTIVE_TEXTURE, &m_ActiveTexture);
            glGetIntegerv(GL_POLYGON_MODE, m_PolygonMode.data());
            glGetBooleani_v(GL_COLOR_WRITEMASK, 0, m_ColorMask.data());
            m_Blend = glIsEnabledi(GL_BLEND, 0);

            for (unsigned int slot = 0; slot < m_TextureCount; ++slot)
            {
                glActiveTexture(GL_TEXTURE0 + slot);
                glGetIntegerv(GL_TEXTURE_BINDING_2D, &m_Textures[slot]);
                glGetIntegerv(GL_SAMPLER_BINDING, &m_Samplers[slot]);
                glBindSampler(slot, 0);
            }

            glDisablei(GL_BLEND, 0);
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
            glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            for (std::size_t i = 0; i < Caps.size(); ++i)
            {
                m_Enabled[i] = glIsEnabled(Caps[i]);
                glDisable(Caps[i]);
            }
        }

        ~FullscreenState()
        {
            for (unsigned int slot = 0; slot < m_TextureCount; ++slot)
            {
                BindTexture(slot, static_cast<GLuint>(m_Textures[slot]));
                glBindSampler(slot, static_cast<GLuint>(m_Samplers[slot]));
            }

            glActiveTexture(static_cast<GLenum>(m_ActiveTexture));
            glUseProgram(static_cast<GLuint>(m_Program));
            glBindVertexArray(static_cast<GLuint>(m_VertexArray));
            glPolygonMode(GL_FRONT_AND_BACK, static_cast<GLenum>(m_PolygonMode[0]));
            glColorMaski(0, m_ColorMask[0], m_ColorMask[1], m_ColorMask[2], m_ColorMask[3]);
            if (m_Blend)
                glEnablei(GL_BLEND, 0);
            for (std::size_t i = 0; i < Caps.size(); ++i)
                if (m_Enabled[i])
                    glEnable(Caps[i]);
        }

        FullscreenState(const FullscreenState&) = delete;
        FullscreenState& operator=(const FullscreenState&) = delete;

        static void BindTexture(unsigned int slot, GLuint texture)
        {
            glActiveTexture(GL_TEXTURE0 + slot);
            glBindTexture(GL_TEXTURE_2D, texture);
        }

        static void Draw(Framebuffer& destination, GLuint vertexArray)
        {
            destination.Begin({0.0F, 0.0F, 0.0F, 1.0F});
            glBindVertexArray(vertexArray);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            destination.End();
        }

    private:
        static constexpr std::array<GLenum, 6> Caps{
            GL_DEPTH_TEST, GL_CULL_FACE, GL_SCISSOR_TEST,
            GL_STENCIL_TEST, GL_RASTERIZER_DISCARD, GL_FRAMEBUFFER_SRGB};
        unsigned int m_TextureCount;
        std::array<GLboolean, Caps.size()> m_Enabled{};
        std::array<GLboolean, 4> m_ColorMask{};
        std::array<GLint, 2> m_PolygonMode{};
        std::array<GLint, 2> m_Textures{};
        std::array<GLint, 2> m_Samplers{};
        GLboolean m_Blend = GL_FALSE;
        GLint m_Program = 0;
        GLint m_VertexArray = 0;
        GLint m_ActiveTexture = GL_TEXTURE0;
    };

} // namespace MyEngine
