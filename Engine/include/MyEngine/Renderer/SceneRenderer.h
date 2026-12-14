// 文件职责：声明基于渲染快照执行场景和多光源阴影绘制的渲染器。
// 拥有 Shader、深度纹理数组和 CSM 参数缓冲，并返回与当前图像对应的拾取映射。

#pragma once

#include <MyEngine/Renderer/RenderSnapshot.h>
#include <MyEngine/Renderer/EnvironmentLighting.h>
#include <MyEngine/Renderer/Shader.h>
#include <MyEngine/Renderer/ShadowMap.h>

#include <span>

namespace MyEngine {

    class Framebuffer;
    class SSAOPass;
    class SceneVisibility;

    struct VisibilityStatistics
    {
        std::size_t Items = 0, CameraItems = 0;
        std::size_t CameraBoxTests = 0, ShadowBoxTests = 0;
        std::size_t ColorDraws = 0, ShadowDraws = 0;
        double PrepareMs = 0.0, QueryMs = 0.0;
        bool Rebuilt = false;
    };

    struct ReflectionProbeWeights
    {
        EntityID Target = 0;
        std::array<EntityID, 2> Probes{};
        std::array<float, 2> Local{};
        float Sky = 1.0F;
    };

    // 与本次输出图像配套的拾取映射。不持有 Scene 或 GPU 资源。
    struct SceneRenderResult
    {
        std::uint64_t FrameNumber = 0;
        std::vector<EntityID> PickEntities;
        // 借用的灰度预览纹理，供同一帧的 UI 读取。渲染器拥有并复用它。
        unsigned int AmbientOcclusionTexture = 0;
        int SceneSamples = 1; // 实际用于绘制本帧颜色的采样数。
        VisibilityStatistics Visibility;
        ReflectionProbeWeights ReflectionWeights;

        // 背景、关闭拾取、失效映射或越界编号统一返回未选中 ID 0。
        [[nodiscard]] EntityID ResolvePickIndex(int index) const;
    };

    // 执行绘制，不读取实时 Scene，不处理编辑器输入或运行时更新。
    // 构造、Render 和析构都必须在拥有有效 OpenGL 上下文的线程上调用。
    class SceneRenderer final
    {
    public:
        SceneRenderer(const std::filesystem::path& vertexPath,
            const std::filesystem::path& fragmentPath,
            const std::filesystem::path& shadowVertexPath,
            const std::filesystem::path& shadowFragmentPath);

        ~SceneRenderer();
        [[nodiscard]] std::shared_ptr<const EnvironmentLighting> LoadEnvironment(
            const std::filesystem::path& source) const;
        [[nodiscard]] std::shared_ptr<const ReflectionProbeTexture> BakeReflectionProbe(
            const Scene& scene, const glm::vec3& position, float captureFar, EntityID excludedEntity = 0) const;
        [[nodiscard]] SceneRenderResult Render(
            const RenderSnapshot& snapshot, Framebuffer& target) const;

    private:
        EnvironmentPass& GetEnvironmentPass() const;
        Framebuffer* GetMultisampleTarget(const Framebuffer& target, int samples) const;
        void RenderPicking(const RenderSnapshot& snapshot, Framebuffer& target,
            std::span<const std::size_t> visibleItems) const;
        void BindMaterial(const Material& defaults, const MaterialOverrides& overrides) const;

        unsigned int m_CascadeBuffer = 0;
        Shader m_ModelShader;
        Shader m_ShadowShader;
        // 按实际开启的灯数增长，纹理单元固定为 2/3/4。
        mutable std::unique_ptr<ShadowMap> m_DirectionalShadows;
        mutable std::unique_ptr<ShadowMap> m_SpotShadows;
        mutable std::unique_ptr<ShadowMap> m_PointShadows;
        Texture2D m_WhiteDiffuse;
        Texture2D m_BlackSpecular;
        std::filesystem::path m_ModelVertexPath;
        std::filesystem::path m_ShaderDirectory;
        mutable std::unique_ptr<EnvironmentPass> m_EnvironmentPass;
        mutable std::unique_ptr<SSAOPass> m_SSAOPass;
        mutable std::unique_ptr<Framebuffer> m_MultisampleTarget;
        mutable std::unique_ptr<Shader> m_PickingShader;
        std::unique_ptr<SceneVisibility> m_Visibility;
        mutable bool m_MultisampleUnavailable = false;
    };

} // namespace MyEngine
