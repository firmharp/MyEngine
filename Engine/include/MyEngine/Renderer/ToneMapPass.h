// 文件职责：声明将线性 HDR 场景颜色转换为普通显示颜色的后处理通道。
// 通过曝光和色调映射生成编辑器视口可显示的结果，不承担场景几何或拾取绘制。

#pragma once

#include <MyEngine/Renderer/Shader.h>

namespace MyEngine {

    class Framebuffer;

    // 将线性 HDR 颜色变成普通视口可显示的 sRGB 值。
    class ToneMapPass final
    {
    public:
        ToneMapPass(const std::filesystem::path& vertexPath, const std::filesystem::path& fragmentPath);
        ~ToneMapPass();

        void Render(const Framebuffer& source, Framebuffer& destination, float exposureEV,
            const Framebuffer* bloom = nullptr, float bloomIntensity = 0.0F) const;

    private:
        Shader m_Shader;
        unsigned int m_VertexArray = 0;
    };

} // namespace MyEngine
