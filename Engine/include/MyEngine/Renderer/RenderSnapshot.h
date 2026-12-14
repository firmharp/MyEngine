// 文件职责：定义渲染所需的相机、灯光、绘制项、设置及不可变场景快照接口。
// 动态数据按值复制，大型只读模型共享引用，使渲染不依赖实时实体或组件地址。

#pragma once

#include <MyEngine/Animation/Animator.h>
#include <MyEngine/Scene/Scene.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace MyEngine {

    // 相机控制属于编辑器/玩法；渲染只接收计算好的值。
    struct RenderCamera
    {
        glm::mat4 View{1.0F};
        glm::mat4 Projection{1.0F};
        glm::vec3 Position{0.0F};
    };

    struct DirectionalLightData
    {
        glm::vec3 Direction{-0.4F, -1.0F, -0.6F};
        glm::vec3 Diffuse{0.75F};
        glm::vec3 Specular{0.25F};
        DirectionalShadowSettings Shadows;
    };

    struct PointLightData
    {
        glm::vec3 Position;
        glm::vec3 Radiance;
        float Range;
        LocalShadowSettings Shadows;
    };

    // 程序天空与材质环境光共享线性颜色。Direction 指向太阳，与光线传播方向相反。
    struct ProceduralSkyData
    {
        glm::vec3 Direction{0.0F, 1.0F, 0.0F};
        glm::vec3 Zenith{0.0F};
        glm::vec3 Horizon{0.0F};
        glm::vec3 Ground{0.0F};
        glm::vec3 Sun{0.0F};
    };

    struct SpotLightData
    {
        glm::vec3 Position;
        glm::vec3 Direction;
        glm::vec3 Radiance;
        float Range;
        float InnerAngleDegrees;
        float OuterAngleDegrees;
        LocalShadowSettings Shadows;
    };

    struct SSAOSettings
    {
        bool Enabled = false;
        float Radius = 0.6F; // 场景单位。
        float Bias = 0.015F;
        float Strength = 1.5F;
    };

    enum class VisibilityMode { All, Linear, BVH };

    struct RenderSettings
    {
        std::array<float, 4> ClearColor{0.1F, 0.1F, 0.1F, 1.0F};
        glm::vec3 AmbientLight{0.35F};
        DirectionalLightData DefaultLight; // 供没有灯光实体的场景使用。
        bool EnablePicking = true;
        bool DebugCascades = false;
        EntityID IsolatedLight = 0; // 编辑器诊断：0 表示正常显示所有灯光。
        SSAOSettings SSAO;
        int MSAASamples = 1; // 本帧场景颜色请求的采样数。当前支持 1 或 4。
        VisibilityMode Visibility = VisibilityMode::All;
        bool CaptureReflectionProbe = false;
        EntityID ExcludeFromCapture = 0;
        EntityID InspectReflectionWeights = 0;
    };

    struct RenderReflectionProbe
    {
        EntityID Entity;
        glm::vec3 Position;
        float InnerRadius, OuterRadius;
        std::shared_ptr<const ReflectionProbeTexture> Texture;
    };

    struct RenderItem
    {
        EntityID Entity = 0;
        glm::mat4 WorldTransform{1.0F};
        // 大型只读模型资源共享，矩阵独立复制；不借用 Entity/组件地址。
        std::shared_ptr<const Model> Asset;
        MaterialOverrides Overrides;
        std::optional<AnimationPose> Pose;
        ModelBounds WorldBounds{};
    };

    // Capture 后仅提供只读访问，场景修改/删除不会改变这一帧的动态数据。
    // 当前仍在单线程使用。共享 Model 的最终释放仍需要有效 OpenGL 上下文，
    // 此类本身不实现线程同步、GPU 延迟销毁或可变材质的版本管理。
    class RenderSnapshot final
    {
    public:
        // 与 model.frag 中的 uniform 数组容量对应。
        static constexpr std::size_t MaxDirectionalLights = 4;
        static constexpr std::size_t MaxPointLights = 8;
        static constexpr std::size_t MaxSpotLights = 8;

        [[nodiscard]] static RenderSnapshot Capture(
            const Scene& scene, const RenderCamera& camera,
            const RenderSettings& settings, std::uint64_t frameNumber,
            const std::unordered_map<EntityID, AnimationPlayback>* animations = nullptr);

        [[nodiscard]] const RenderCamera& Camera() const { return m_Camera; }
        [[nodiscard]] const RenderSettings& Settings() const { return m_Settings; }
        [[nodiscard]] const SceneEnvironment& Environment() const { return m_Environment; }
        [[nodiscard]] const ProceduralSkyData& Sky() const { return m_Sky; }
        [[nodiscard]] const std::vector<RenderItem>& Items() const { return m_Items; }
        [[nodiscard]] const std::vector<RenderReflectionProbe>& ReflectionProbes() const { return m_ReflectionProbes; }
        [[nodiscard]] const std::vector<DirectionalLightData>& DirectionalLights() const { return m_DirectionalLights; }
        [[nodiscard]] const std::vector<PointLightData>& PointLights() const { return m_PointLights; }
        [[nodiscard]] const std::vector<SpotLightData>& SpotLights() const { return m_SpotLights; }
        [[nodiscard]] std::uint64_t FrameNumber() const { return m_FrameNumber; }

    private:
        RenderSnapshot() = default;

        RenderCamera m_Camera;
        RenderSettings m_Settings;
        SceneEnvironment m_Environment;
        ProceduralSkyData m_Sky;
        std::vector<RenderItem> m_Items;
        std::vector<RenderReflectionProbe> m_ReflectionProbes;
        std::vector<DirectionalLightData> m_DirectionalLights;
        std::vector<PointLightData> m_PointLights;
        std::vector<SpotLightData> m_SpotLights;
        std::uint64_t m_FrameNumber = 0;
    };

} // namespace MyEngine
