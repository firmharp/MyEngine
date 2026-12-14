// 文件职责：声明场景离屏帧缓冲，管理颜色输出、可选整数拾取附件及深度附件。
// 支持普通颜色与 HDR 格式，并提供绘制目标切换、恢复以及拾取编号读取接口。

#pragma once

#include <array>

namespace MyEngine {

    enum class FramebufferColorFormat { RGBA8, RGBA16F };

    struct FramebufferOptions
    {
        FramebufferColorFormat ColorFormat = FramebufferColorFormat::RGBA8;
        bool EnablePicking = true;
        bool EnableDepth = true;
        bool SampleableDepth = false; // 启用深度时，用纹理代替 Renderbuffer。
        int Samples = 1;
    };

    // 独占离屏绘制目标、颜色纹理和深度缓冲，生命周期内需要有效的 OpenGL 上下文。
    class Framebuffer final
    {
    public:
        Framebuffer(int width, int height, const FramebufferOptions& options = {});
        ~Framebuffer();

        Framebuffer(const Framebuffer&) = delete;
        Framebuffer& operator=(const Framebuffer&) = delete;

        // Begin 切换绘制目标并清空附件，End 恢复原绘制目标。同一对象的调用不能嵌套。
        void Begin(const std::array<float, 4>& clearColor);
        void End();

        [[nodiscard]] int Width() const { return m_Width; }
        [[nodiscard]] int Height() const { return m_Height; }
        [[nodiscard]] int Samples() const { return m_Samples; }
        [[nodiscard]] FramebufferColorFormat ColorFormat() const { return m_ColorFormat; }
        [[nodiscard]] bool HasPicking() const { return m_PickTexture != 0; }
        [[nodiscard]] bool HasDepth() const { return m_DepthBuffer != 0 || m_DepthTexture != 0; }
        // 单采样目标的颜色可借给 ImGui 等采样。多采样颜色需先解析，返回 0。
        [[nodiscard]] unsigned int ColorTextureID() const { return m_ColorTexture; }
        [[nodiscard]] unsigned int PickTextureID() const { return m_PickTexture; }
        [[nodiscard]] unsigned int DepthTextureID() const { return m_DepthTexture; }
        // 将多采样颜色解析到同尺寸、同格式的单采样目标。只写颜色附件 0。
        void ResolveColorTo(Framebuffer& destination) const;
        // 将单采样颜色复制到已分配的 Cubemap 面，face 按 +X、-X、+Y、-Y、+Z、-Z 排列。
        void CopyColorToCubemapFace(unsigned int cubemap, int face) const;
        // 读取左下角为原点的像素，背景或越界返回 -1。
        [[nodiscard]] int ReadPickIndex(int x, int y) const;

    private:
        void Release();

        int m_Width;
        int m_Height;
        int m_Samples;
        FramebufferColorFormat m_ColorFormat;
        unsigned int m_Framebuffer = 0;
        unsigned int m_ColorTexture = 0;
        unsigned int m_ColorBuffer = 0;
        unsigned int m_PickTexture = 0;
        unsigned int m_DepthBuffer = 0;
        unsigned int m_DepthTexture = 0;

        int m_PreviousFramebuffer = 0;
        int m_PreviousViewport[4]{};
    };

} // namespace MyEngine
