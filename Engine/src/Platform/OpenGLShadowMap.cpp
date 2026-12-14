// 文件职责：创建二维、立方体或二维数组深度纹理，并连接到仅写深度的阴影帧缓冲。
// 绘制前切换面或数组层并清除深度，结束时恢复视口、程序及相关深度、剔除和裁剪状态。

#include <MyEngine/Renderer/ShadowMap.h>
#include <glad/gl.h>
#include <stdexcept>

namespace MyEngine {
    ShadowMap::ShadowMap(int resolution, bool cubemap, int arrayLayers)
        : m_Resolution(resolution), m_Cubemap(cubemap), m_ArrayLayers(arrayLayers)
    {
        GLint maxLayers = 0;
        glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &maxLayers);
        if (arrayLayers < 0 || arrayLayers > maxLayers || (cubemap && arrayLayers))
            throw std::invalid_argument("Invalid shadow array layers");
        GLint limit = 0;
        glGetIntegerv(cubemap ? GL_MAX_CUBE_MAP_TEXTURE_SIZE : GL_MAX_TEXTURE_SIZE, &limit);
        if (resolution <= 0 || resolution > limit)
            throw std::invalid_argument("Invalid shadow resolution");
        const GLenum target = arrayLayers ? GL_TEXTURE_2D_ARRAY : cubemap ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;
        GLint draw = 0, read = 0, texture = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
        glGetIntegerv(arrayLayers ? GL_TEXTURE_BINDING_2D_ARRAY : cubemap ? GL_TEXTURE_BINDING_CUBE_MAP : GL_TEXTURE_BINDING_2D, &texture);
        glGenTextures(1, &m_DepthTexture);
        glBindTexture(target, m_DepthTexture);
        if (arrayLayers)
            glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, resolution, resolution,
                arrayLayers, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        else for (int face = 0; face < (cubemap ? 6 : 1); ++face)
            glTexImage2D(cubemap ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + face : GL_TEXTURE_2D,
                0, GL_DEPTH_COMPONENT24, resolution, resolution, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(target, GL_TEXTURE_WRAP_S, cubemap ? GL_CLAMP_TO_EDGE : GL_CLAMP_TO_BORDER);
        glTexParameteri(target, GL_TEXTURE_WRAP_T, cubemap ? GL_CLAMP_TO_EDGE : GL_CLAMP_TO_BORDER);
        glTexParameteri(target, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        if (cubemap) glTexParameteri(target, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
        const float border[] = {1, 1, 1, 1};
        glTexParameterfv(target, GL_TEXTURE_BORDER_COLOR, border);
        glGenFramebuffers(1, &m_Framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, m_Framebuffer);
        if (arrayLayers)
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, m_DepthTexture, 0, 0);
        else
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                cubemap ? GL_TEXTURE_CUBE_MAP_POSITIVE_X : GL_TEXTURE_2D, m_DepthTexture, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        const auto status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
        glBindTexture(target, texture);
        if (status != GL_FRAMEBUFFER_COMPLETE)
        {
            glDeleteFramebuffers(1, &m_Framebuffer);
            glDeleteTextures(1, &m_DepthTexture);
            throw std::runtime_error("Shadow framebuffer is incomplete");
        }
    }
    ShadowMap::~ShadowMap()
    {
        glDeleteFramebuffers(1, &m_Framebuffer);
        glDeleteTextures(1, &m_DepthTexture);
    }
    void ShadowMap::Begin(int face)
    {
        if (face < 0 || face >= (m_ArrayLayers ? m_ArrayLayers : m_Cubemap ? 6 : 1)) throw std::out_of_range("Invalid shadow face");
        if (m_Active) throw std::logic_error("Nested shadow pass");
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &m_PreviousFramebuffer);
        glGetIntegerv(GL_VIEWPORT, m_Viewport);
        glGetIntegerv(GL_DEPTH_FUNC, &m_DepthFunc);
        glGetIntegerv(GL_CURRENT_PROGRAM, &m_Program);
        glGetDoublev(GL_DEPTH_RANGE, m_DepthRange);
        GLboolean write = GL_FALSE;
        glGetBooleanv(GL_DEPTH_WRITEMASK, &write);
        m_DepthWrite = write != GL_FALSE;
        m_DepthTest = glIsEnabled(GL_DEPTH_TEST) != GL_FALSE;
        m_Scissor = glIsEnabled(GL_SCISSOR_TEST) != GL_FALSE;
        m_Cull = glIsEnabled(GL_CULL_FACE) != GL_FALSE;
        m_PolygonOffset = glIsEnabled(GL_POLYGON_OFFSET_FILL) != GL_FALSE;
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_Framebuffer);
        if (m_ArrayLayers)
            glFramebufferTextureLayer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, m_DepthTexture, 0, face);
        else if (m_Cubemap)
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, m_DepthTexture, 0);
        glViewport(0, 0, m_Resolution, m_Resolution);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
        glDepthRange(0, 1);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_POLYGON_OFFSET_FILL);
        const float depth = 1.0F;
        glClearBufferfv(GL_DEPTH, 0, &depth);
        m_Active = true;
    }
    void ShadowMap::End()
    {
        if (!m_Active) return;
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_PreviousFramebuffer);
        glViewport(m_Viewport[0], m_Viewport[1], m_Viewport[2], m_Viewport[3]);
        glDepthFunc(m_DepthFunc);
        glDepthMask(m_DepthWrite ? GL_TRUE : GL_FALSE);
        glDepthRange(m_DepthRange[0], m_DepthRange[1]);
        const auto restore = [](GLenum state, bool enabled) {
            if (enabled) glEnable(state); else glDisable(state);
        };
        restore(GL_DEPTH_TEST, m_DepthTest);
        restore(GL_SCISSOR_TEST, m_Scissor);
        restore(GL_CULL_FACE, m_Cull);
        restore(GL_POLYGON_OFFSET_FILL, m_PolygonOffset);
        glUseProgram(m_Program);
        m_Active = false;
    }
    void ShadowMap::Bind(unsigned int slot) const
    {
        glActiveTexture(GL_TEXTURE0 + slot);
        glBindTexture(m_ArrayLayers ? GL_TEXTURE_2D_ARRAY : m_Cubemap ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D, m_DepthTexture);
    }
}
