// 文件职责：创建并释放场景颜色纹理、整数拾取纹理及深度缓冲等 OpenGL 帧缓冲附件。
// 实现离屏绘制目标切换和清除、MSAA 颜色解析，以及鼠标拾取编号读回。

#include <MyEngine/Renderer/Framebuffer.h>

#include <glad/gl.h>
#include <stdexcept>

namespace MyEngine {

    Framebuffer::Framebuffer(int width, int height, const FramebufferOptions& options)
        : m_Width(width), m_Height(height), m_Samples(options.Samples), m_ColorFormat(options.ColorFormat)
    {
        if (width <= 0 || height <= 0)
            throw std::invalid_argument("Framebuffer size must be positive");
        if (options.SampleableDepth && !options.EnableDepth)
            throw std::invalid_argument("Sampleable depth requires a depth attachment");
        if (m_Samples < 1 || (m_Samples > 1 && (options.EnablePicking || options.SampleableDepth)))
            throw std::invalid_argument("Multisample targets require renderbuffers and separate picking");
        if (m_Samples > 1)
        {
            GLint maxSamples = 0;
            glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
            if (m_Samples > maxSamples)
                throw std::runtime_error("Requested MSAA sample count is unavailable");
        }

        // 创建附件需要临时修改绑定，完成后恢复调用方原来的状态。
        GLint previousFramebuffer = 0;
        GLint previousTexture = 0;
        GLint previousRenderbuffer = 0;
        GLint previousUnpackBuffer = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousFramebuffer);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
        glGetIntegerv(GL_RENDERBUFFER_BINDING, &previousRenderbuffer);
        glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &previousUnpackBuffer);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);

        glGenFramebuffers(1, &m_Framebuffer);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_Framebuffer);

        const bool hdr = options.ColorFormat == FramebufferColorFormat::RGBA16F;
        bool samplesMatch = true;
        const auto attachRenderbuffer = [&](GLuint& buffer, GLenum attachment, GLenum format) {
            glGenRenderbuffers(1, &buffer);
            glBindRenderbuffer(GL_RENDERBUFFER, buffer);
            if (m_Samples > 1)
            {
                glRenderbufferStorageMultisample(GL_RENDERBUFFER, m_Samples, format, width, height);
                GLint actual = 0;
                glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &actual);
                if (actual != m_Samples)
                {
                    // 某些格式可能拒绝该采样数或向上取整，交给上层回退。
                    if (actual == 0) (void)glGetError();
                    samplesMatch = false;
                }
            }
            else
                glRenderbufferStorage(GL_RENDERBUFFER, format, width, height);
            glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, attachment, GL_RENDERBUFFER, buffer);
        };
        if (m_Samples > 1)
            attachRenderbuffer(m_ColorBuffer, GL_COLOR_ATTACHMENT0, hdr ? GL_RGBA16F : GL_RGBA8);
        else
        {
            // 单采样颜色直接保存在可采样的二维纹理。
            glGenTextures(1, &m_ColorTexture);
            glBindTexture(GL_TEXTURE_2D, m_ColorTexture);
            glTexImage2D(GL_TEXTURE_2D, 0, hdr ? GL_RGBA16F : GL_RGBA8, width, height, 0,
                GL_RGBA, hdr ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                GL_TEXTURE_2D, m_ColorTexture, 0);
        }

        // 有符号整数附件保存本帧拾取编号，整数纹理使用最近点过滤。
        if (options.EnablePicking)
        {
            glGenTextures(1, &m_PickTexture);
            glBindTexture(GL_TEXTURE_2D, m_PickTexture);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R32I, width, height, 0,
                GL_RED_INTEGER, GL_INT, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT1,
                GL_TEXTURE_2D, m_PickTexture, 0);
        }
        const GLenum attachments[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(options.EnablePicking ? 2 : 1, attachments);

        if (options.SampleableDepth)
        {
            glGenTextures(1, &m_DepthTexture);
            glBindTexture(GL_TEXTURE_2D, m_DepthTexture);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, width, height, 0,
                GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                GL_TEXTURE_2D, m_DepthTexture, 0);
        }
        else if (options.EnableDepth)
            attachRenderbuffer(m_DepthBuffer, GL_DEPTH_ATTACHMENT, GL_DEPTH_COMPONENT24);

        const GLenum status = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(previousUnpackBuffer));

        glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(previousRenderbuffer));
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(previousFramebuffer));

        if (status != GL_FRAMEBUFFER_COMPLETE || !samplesMatch)
        {
            // 构造抛异常时不会调用本对象的析构函数，需要主动释放已创建的对象。
            Release();
            throw std::runtime_error("Scene framebuffer is incomplete");
        }
    }

    Framebuffer::~Framebuffer()
    {
        Release();
    }

    void Framebuffer::Release()
    {
        glDeleteFramebuffers(1, &m_Framebuffer);
        glDeleteTextures(1, &m_ColorTexture);
        glDeleteRenderbuffers(1, &m_ColorBuffer);
        glDeleteTextures(1, &m_PickTexture);
        glDeleteRenderbuffers(1, &m_DepthBuffer);
        glDeleteTextures(1, &m_DepthTexture);
    }

    void Framebuffer::Begin(const std::array<float, 4>& clearColor)
    {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &m_PreviousFramebuffer);
        glGetIntegerv(GL_VIEWPORT, m_PreviousViewport);

        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_Framebuffer);
        glViewport(0, 0, m_Width, m_Height);

        // 清掉上一帧留下的画面和遮挡信息，默认深度范围的最远值为 1。
        const float clearDepth = 1.0F;
        glClearBufferfv(GL_COLOR, 0, clearColor.data());
        const GLint emptyPick[] = {-1, -1, -1, -1};
        if (m_PickTexture != 0)
            glClearBufferiv(GL_COLOR, 1, emptyPick);
        if (m_DepthBuffer != 0 || m_DepthTexture != 0)
            glClearBufferfv(GL_DEPTH, 0, &clearDepth);
    }

    void Framebuffer::End()
    {
        // 后续 ImGui 回到原目标绘制，离屏颜色纹理中的像素保留供采样。
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,
            static_cast<GLuint>(m_PreviousFramebuffer));
        glViewport(m_PreviousViewport[0], m_PreviousViewport[1],
            m_PreviousViewport[2], m_PreviousViewport[3]);
    }

    void Framebuffer::ResolveColorTo(Framebuffer& destination) const
    {
        if (m_Samples <= 1 || destination.m_Samples != 1 ||
            m_Width != destination.m_Width || m_Height != destination.m_Height ||
            m_ColorFormat != destination.m_ColorFormat)
            throw std::invalid_argument("MSAA resolve requires a matching single-sample color target");

        GLint previousRead = 0, previousDraw = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousRead);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousDraw);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, m_Framebuffer);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, destination.m_Framebuffer);
        GLint readBuffer = 0, draw0 = 0, draw1 = 0;
        glGetIntegerv(GL_READ_BUFFER, &readBuffer);
        glGetIntegerv(GL_DRAW_BUFFER0, &draw0);
        glGetIntegerv(GL_DRAW_BUFFER1, &draw1);
        const bool hadScissor = glIsEnabled(GL_SCISSOR_TEST) != GL_FALSE;
        glDisable(GL_SCISSOR_TEST);

        // glBlitFramebuffer 会写入所有启用的绘制附件，因此必须排除整数拾取附件。
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glBlitFramebuffer(0, 0, m_Width, m_Height, 0, 0, m_Width, m_Height, GL_COLOR_BUFFER_BIT, GL_NEAREST);

        const GLenum drawBuffers[]{static_cast<GLenum>(draw0), static_cast<GLenum>(draw1)};
        glDrawBuffers(2, drawBuffers);
        glReadBuffer(static_cast<GLenum>(readBuffer));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previousRead));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(previousDraw));
        if (hadScissor) glEnable(GL_SCISSOR_TEST);
    }

    void Framebuffer::CopyColorToCubemapFace(unsigned int cubemap, int face) const
    {
        if (!cubemap || face < 0 || face >= 6 || m_Samples != 1 || m_Width != m_Height ||
            m_ColorFormat != FramebufferColorFormat::RGBA16F)
            throw std::invalid_argument("Cubemap capture needs a square single-sample HDR source");

        GLint previousRead = 0, previousCube = 0, previousReadBuffer = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousRead);
        glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &previousCube);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, m_Framebuffer);
        glGetIntegerv(GL_READ_BUFFER, &previousReadBuffer);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glBindTexture(GL_TEXTURE_CUBE_MAP, cubemap);
        glCopyTexSubImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, 0, 0, 0, 0, m_Width, m_Height);
        glBindTexture(GL_TEXTURE_CUBE_MAP, previousCube);
        glReadBuffer(previousReadBuffer);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, previousRead);
    }

    int Framebuffer::ReadPickIndex(int x, int y) const
    {
        if (m_PickTexture == 0 || x < 0 || y < 0 || x >= m_Width || y >= m_Height)
            return -1;

        GLint previousReadFramebuffer = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousReadFramebuffer);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, m_Framebuffer);
        GLint previousReadBuffer = 0;
        glGetIntegerv(GL_READ_BUFFER, &previousReadBuffer);
        glReadBuffer(GL_COLOR_ATTACHMENT1);
        GLint index = -1;
        glReadPixels(x, y, 1, 1, GL_RED_INTEGER, GL_INT, &index);
        glReadBuffer(static_cast<GLenum>(previousReadBuffer));
        glBindFramebuffer(GL_READ_FRAMEBUFFER,
            static_cast<GLuint>(previousReadFramebuffer));
        return index;
    }

} // namespace MyEngine
