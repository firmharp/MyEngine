// 文件职责：管理环境光的 Cubemap、GPU 预计算流程及天空盒绘制。

#pragma once

#include <MyEngine/Renderer/Shader.h>

#include <memory>
#include <functional>

namespace MyEngine {

    struct RenderCamera;
    struct SceneEnvironment;
    struct ProceduralSkyData;
    class Framebuffer;

    // 生成后只读，可由编辑场景、运行场景和渲染快照共享。
    class EnvironmentLighting final
    {
    public:
        ~EnvironmentLighting();
        EnvironmentLighting(const EnvironmentLighting&) = delete;
        EnvironmentLighting& operator=(const EnvironmentLighting&) = delete;

        void BindIrradiance(unsigned int slot) const;
        void BindPrefilter(unsigned int slot) const;
        [[nodiscard]] float MaxPrefilterLod() const;

    private:
        friend class EnvironmentPass;
        EnvironmentLighting() = default;

        unsigned int m_Environment = 0;
        unsigned int m_Irradiance = 0;
        unsigned int m_Prefilter = 0;
    };

    // 局部探针只需要镜面反射的粗糙度层。
    class ReflectionProbeTexture final
    {
    public:
        ~ReflectionProbeTexture();
        ReflectionProbeTexture(const ReflectionProbeTexture&) = delete;
        ReflectionProbeTexture& operator=(const ReflectionProbeTexture&) = delete;
        void Bind(unsigned int slot) const;
        [[nodiscard]] float MaxLod() const;

    private:
        friend class EnvironmentPass;
        ReflectionProbeTexture() = default;
        unsigned int m_Texture = 0;
    };

    // 在持有 OpenGL 上下文的线程运行。每个渲染器只生成一次 BRDF LUT。
    class EnvironmentPass final
    {
    public:
        explicit EnvironmentPass(const std::filesystem::path& shaderDirectory);
        ~EnvironmentPass();
        EnvironmentPass(const EnvironmentPass&) = delete;
        EnvironmentPass& operator=(const EnvironmentPass&) = delete;

        [[nodiscard]] std::shared_ptr<const EnvironmentLighting> Bake(const std::filesystem::path& source);
        [[nodiscard]] std::shared_ptr<const ReflectionProbeTexture> BakeProbe(
            const std::function<void(Framebuffer&, int)>& renderFace);
        void BindBrdfLut(unsigned int slot) const;
        void DrawSky(const SceneEnvironment& environment, const ProceduralSkyData& sky,
            const RenderCamera& camera, const glm::mat4& worldToEnvironment) const;

    private:
        void PrefilterCubemap(unsigned int source, int sourceSize, unsigned int& destination);
        Shader m_Convert;
        Shader m_Integrate;
        Shader m_Sky;
        unsigned int m_Triangle = 0;
        unsigned int m_BrdfLut = 0;
    };

    // 模型与天空共用一组雾参数，程序天空与材质环境光共用同一组天空颜色。
    void UploadAtmosphere(const Shader& shader, const SceneEnvironment& environment, const ProceduralSkyData& sky);

} // namespace MyEngine
