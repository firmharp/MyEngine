// 文件职责：定义实体及变换、模型、相机、灯光、动画、脚本、刚体和地形组件。
// 提供场景实体管理与组件访问接口，并声明相机、灯光、阴影、脚本和物理配置校验。

#pragma once

#include <MyEngine/Renderer/Material.h>
#include <MyEngine/Animation/AnimationStateMachine.h>
#include <MyEngine/Terrain/Terrain.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace MyEngine {

    class Model;
    class EnvironmentLighting;
    class ReflectionProbeTexture;

    // ID 在当前 Scene 内有效。0 留给编辑器表示未选中实体。
    using EntityID = std::uint64_t;

    struct TransformComponent
    {
        glm::vec3 Position{ 0.0F };
        glm::vec3 RotationDegrees{ 0.0F };
        glm::vec3 Scale{ 1.0F };

        [[nodiscard]] glm::mat4 Matrix() const;
    };

    struct ModelComponent
    {
        // 多个实体可以共享一份只读模型资源，空指针表示没有模型可画。
        std::shared_ptr<const Model> Asset;
        MaterialOverrides Overrides{};
        bool Visible = true; // 运行时的绘制开关，保留原模型资源和材质。
    };

    struct CameraComponent
    {
        float FovDegrees = 45.0F;
        float NearClip = 0.1F;
        float FarClip = 100.0F;

        [[nodiscard]] bool IsValid() const;
    };

    enum class LightType { Directional, Point, Spot };

    enum class ShadowFilterQuality { Low = 0, Medium = 1, High = 2 };
    enum class ShadowFilterMode { PCF = 0, PCSS = 1 }; // Enabled=false 表示硬阴影。
    struct ShadowFilterSettings
    {
        bool Enabled = true;
        ShadowFilterQuality Quality = ShadowFilterQuality::Medium;
        float Radius = 1.0F; // 阴影纹素尺度；0 与关闭过滤相同，最大 8。
        ShadowFilterMode Mode = ShadowFilterMode::PCF;
        float SourceRadius = 0.1F; // 点光/聚光发光面半径，世界单位。
        float AngularRadiusDegrees = 0.25F; // 方向光角半径，不使用虚拟观察点距离。
        float MaxRadius = 32.0F; // PCSS 过滤半径上限，纹素。
        float SearchRadius = 64.0F; // 遮挡物搜索半径上限，纹素。
        [[nodiscard]] bool IsValid() const;
    };

    // 局部光的远裁剪距离直接使用 Range；Bias 使用归一化深度单位。
    struct LocalShadowSettings
    {
        bool Enabled = false;
        float NearClip = 0.1F;
        float MinBias = 0.0001F;
        float SlopeBias = 0.0005F;
        ShadowFilterSettings Filter;
        [[nodiscard]] bool IsValid() const;
    };

    struct DirectionalShadowSettings
    {
        bool Enabled = false;
        glm::vec3 Center{0.0F};
        float HalfExtent = 20.0F;
        float Distance = 40.0F;
        float NearClip = 0.1F;
        float FarClip = 100.0F;
        float MinBias = 0.0005F;
        float SlopeBias = 0.005F;
        ShadowFilterSettings Filter;
        bool UseCSM = false;
        float ShadowDistance = 80.0F;
        float SplitLambda = 0.65F;
        float CascadeBlendRatio = 0.1F;
        float DistanceFadeRatio = 0.1F;
        float DepthPadding = 5.0F;
        float TexelBias = 0.5F;
        float SlopeTexelBias = 1.0F;
        float MaxSoftnessWorld = 0.5F;
        [[nodiscard]] bool IsValid() const;
    };

    struct LightComponent
    {
        static constexpr float MaxIntensity = 1000.0F;

        LightType Type = LightType::Directional;
        bool Enabled = true;
        glm::vec3 Color{1.0F};
        float Intensity = 1.0F;
        float Range = 5.0F; // 点光源的世界空间影响距离。
        DirectionalShadowSettings Shadows;
        LocalShadowSettings LocalShadows;
        float InnerAngleDegrees = 15.0F; // 光轴到内锥边缘的半角。
        float OuterAngleDegrees = 25.0F;

        [[nodiscard]] bool IsValid() const;
    };

    enum class NativeScriptType
    {
        Rotate
    };

    struct NativeScriptComponent
    {
        NativeScriptType Type = NativeScriptType::Rotate;
        float DegreesPerSecond = 45.0F;

        [[nodiscard]] bool IsValid() const;
    };

    enum class RigidBodyType { Static, Dynamic };

    struct RigidBodyComponent
    {
        RigidBodyType Type = RigidBodyType::Static;
        float Friction = 0.5F;
        float Restitution = 0.0F;
        float MassKg = 0.0F; // 动态刚体质量；0 表示沿用 Jolt 按形状体积计算的质量。
    };

    struct BoxColliderComponent
    {
        glm::vec3 HalfExtents{0.5F};
        glm::vec3 Offset{0.0F};
    };

    // 第一版只支持带盒碰撞体的刚体，配置作为一组添加和移除。
    struct BoxPhysicsComponent
    {
        RigidBodyComponent Body;
        BoxColliderComponent Collider;

        [[nodiscard]] bool IsValid() const;
    };

    struct TerrainComponent
    {
        TerrainSettings Settings;
        // 渲染网格和运行时碰撞使用同一份不可变采样，Play 时不重复读取文件。
        std::shared_ptr<const TerrainHeightSamples> Heights;
    };

    // 仅保存实体的动画配置；播放时间和姿势由运行时的 AnimationPlayer 持有。
    struct AnimatorComponent
    {
        std::string ClipName;
        bool Loop = true;
        float PlaybackSpeed = 1.0F;
        std::optional<AnimationStateMachineDefinition> StateMachine{};

        // 按名字解析，不依赖资源导出时的片段序号；模型有节点动画即可，不要求蒙皮。
        [[nodiscard]] std::optional<std::size_t> ResolveClip(const Model& model) const;
    };

    // 烘焙纹理由编辑场景和 Play 的场景副本共享，序列化只保存设置。
    struct ReflectionProbeComponent
    {
        bool Enabled = true;
        float CaptureFar = 60.0F;
        float InnerRadius = 5.0F;
        float OuterRadius = 12.0F;
        std::shared_ptr<const ReflectionProbeTexture> BakedAsset;
        glm::vec3 BakedPosition{0.0F};
        float BakedFar = 0.0F;

        [[nodiscard]] bool IsValid() const;
        [[nodiscard]] bool HasBakeAt(const glm::vec3& position) const
        {
            return BakedAsset && BakedPosition == position && BakedFar == CaptureFar;
        }
    };

    struct Entity
    {
        EntityID ID;
        std::string Name;
        TransformComponent Transform;
        ModelComponent RenderModel;
        std::optional<CameraComponent> Camera;
        std::optional<NativeScriptComponent> NativeScript{};
        std::optional<BoxPhysicsComponent> BoxPhysics{};
        std::optional<LightComponent> Light{};
        std::optional<TerrainComponent> Terrain{};
        std::optional<AnimatorComponent> Animator{};
        std::optional<ReflectionProbeComponent> ReflectionProbe{};

        [[nodiscard]] bool HasPhysics() const
        {
            return BoxPhysics || (Terrain && Terrain->Settings.EnableCollision);
        }
    };

    struct HeightFogSettings
    {
        bool Enabled = false;
        bool MatchProceduralSky = true;
        glm::vec3 Color{0.38F, 0.53F, 0.65F}; // 雾色以线性 RGB 保存。
        float Density = 0.035F; // 基准消光系数，单位为场景距离的倒数。
        float StartDistance = 4.0F;
        float BaseHeight = -2.0F;
        float HeightFalloff = 0.18F; // 雾密度随世界 Y 高度下降的速率。0 表示均匀距离雾。
    };

    // 编辑场景与运行时共享只读 HDR 纹理，各自保留天空与雾设置。
    struct SceneEnvironment
    {
        std::filesystem::path SourcePath;
        std::shared_ptr<const EnvironmentLighting> Asset;
        float Intensity = 1.0F;
        float RotationDegrees = 0.0F;
        bool Enabled = false;
        bool ShowSkybox = true;
        bool UseProceduralSky = false;
        HeightFogSettings Fog;
    };

    class Scene
    {
    public:
        [[nodiscard]] SceneEnvironment& Environment() { return m_Environment; }
        [[nodiscard]] const SceneEnvironment& Environment() const { return m_Environment; }
        // 第一盏启用且配置有效的方向光决定程序天空的太阳方向。
        [[nodiscard]] const Entity* SkySun() const;

        EntityID CreateEntity(
            std::string name,
            const TransformComponent& transform,
            std::shared_ptr<const Model> model = nullptr,
            std::optional<CameraComponent> camera = std::nullopt);

        bool DestroyEntity(EntityID id);
        // 借出场景中可编辑的组件，找不到时返回 nullptr。增删实体后应按 ID 重新查找。
        [[nodiscard]] TransformComponent* FindTransform(EntityID id);
        [[nodiscard]] ModelComponent* FindModel(EntityID id);
        [[nodiscard]] const TerrainSettings* FindTerrain(EntityID id) const;
        // 成功生成新网格后再替换，失败时保留原有地形和材质覆盖。
        bool SetTerrain(EntityID id, TerrainSettings settings);
        [[nodiscard]] CameraComponent* FindCamera(EntityID id);
        [[nodiscard]] LightComponent* FindLight(EntityID id);
        bool SetLight(EntityID id, std::optional<LightComponent> light);
        [[nodiscard]] ReflectionProbeComponent* FindReflectionProbe(EntityID id);
        bool SetReflectionProbe(EntityID id, std::optional<ReflectionProbeComponent> probe);
        [[nodiscard]] NativeScriptComponent* FindNativeScript(EntityID id);
        bool SetNativeScript(EntityID id, std::optional<NativeScriptComponent> script);
        [[nodiscard]] const AnimatorComponent* FindAnimator(EntityID id) const;
        bool SetAnimator(EntityID id, std::optional<AnimatorComponent> animator);
        [[nodiscard]] BoxPhysicsComponent* FindBoxPhysics(EntityID id);
        bool SetBoxPhysics(EntityID id, std::optional<BoxPhysicsComponent> physics);
        bool SetPrimaryCamera(EntityID id);
        [[nodiscard]] const Entity* PrimaryCamera() const;
        // 一个场景只指定一个出生点。实体的 Transform.Position 是物理胶囊脚底。
        bool SetPlayerSpawn(EntityID id);
        [[nodiscard]] const Entity* PlayerSpawn() const;
        void Clear();

        [[nodiscard]] const std::vector<Entity>& Entities() const
        {
            return m_Entities;
        }

    private:
        SceneEnvironment m_Environment;
        std::vector<Entity> m_Entities;
        EntityID m_NextID = 1;
        EntityID m_PrimaryCameraID = 0;
        EntityID m_PlayerSpawnID = 0;
    };

} // namespace MyEngine
