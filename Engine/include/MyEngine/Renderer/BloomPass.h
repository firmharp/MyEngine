// 文件职责：定义 Bloom 参数及光晕纹理的生成接口。
// 使用两张半分辨率 HDR 缓冲完成高亮提取与横纵模糊。

#pragma once

#include <MyEngine/Renderer/Shader.h>

#include <memory>

namespace MyEngine {

    class Framebuffer;

    struct BloomSettings
    {
        bool Enabled = false;
        float Threshold = 1.0F;
        float SoftKnee = 0.5F;
        float Intensity = 0.15F;
        float Radius = 1.0F;
    };

    class BloomPass final
    {
    public:
        explicit BloomPass(const std::filesystem::path& shaderDirectory);
        ~BloomPass();
        BloomPass(const BloomPass&) = delete;
        BloomPass& operator=(const BloomPass&) = delete;

        // 返回借用的 HDR 光晕缓冲。关闭或强度为零时返回 nullptr。
        // 光晕会在下一次 Render 中更新，尺寸改变时会替换缓冲。
        [[nodiscard]] const Framebuffer* Render(const Framebuffer& source, const BloomSettings& settings);

    private:
        void Resize(int width, int height);

        Shader m_Extract;
        Shader m_Blur;
        unsigned int m_VertexArray = 0;
        std::unique_ptr<Framebuffer> m_Bright;
        std::unique_ptr<Framebuffer> m_Temporary;
    };

} // namespace MyEngine
