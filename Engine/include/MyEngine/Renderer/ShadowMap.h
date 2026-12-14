// 文件职责：声明支持二维、立方体和二维数组的阴影深度绘制目标。
// 提供按面或层开始绘制、恢复状态及绑定深度纹理的接口，供不同光源共用。

#pragma once

namespace MyEngine {
    // 二维、立方体或二维数组深度目标，生命周期内需要有效 OpenGL 上下文。
    class ShadowMap final
    {
    public:
        explicit ShadowMap(int resolution = 2048, bool cubemap = false, int arrayLayers = 0);
        ~ShadowMap();
        ShadowMap(const ShadowMap&) = delete;
        ShadowMap& operator=(const ShadowMap&) = delete;
        // 数组模式传 layer，立方体模式传 face，普通二维模式传 0。
        void Begin(int face = 0);
        void End();
        void Bind(unsigned int slot) const;
        [[nodiscard]] int Layers() const { return m_ArrayLayers; }
    private:
        unsigned int m_Framebuffer = 0, m_DepthTexture = 0;
        int m_Resolution;
        bool m_Cubemap;
        int m_ArrayLayers;
        int m_PreviousFramebuffer = 0, m_Viewport[4]{}, m_DepthFunc = 0, m_Program = 0;
        double m_DepthRange[2]{};
        bool m_DepthTest = false, m_DepthWrite = false, m_Scissor = false;
        bool m_Cull = false, m_PolygonOffset = false, m_Active = false;
    };
}
