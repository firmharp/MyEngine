// 文件职责：实现实体创建、删除、组件查找与配置替换，以及主相机选择和场景清理。
// 计算变换矩阵、校验组件数据，并在地形重建成功后更新渲染模型与共享高度采样。

#include <MyEngine/Scene/Scene.h>
#include <MyEngine/Renderer/Model.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace MyEngine {

    glm::mat4 TransformComponent::Matrix() const
    {
        // 组成 T * Rz * Ry * Rx * S，作用到顶点时从右向左，先缩放、最后平移。
        glm::mat4 matrix = glm::translate(glm::mat4(1.0F), Position);

        matrix = glm::rotate(matrix, glm::radians(RotationDegrees.z),
            glm::vec3(0.0F, 0.0F, 1.0F));
        matrix = glm::rotate(matrix, glm::radians(RotationDegrees.y),
            glm::vec3(0.0F, 1.0F, 0.0F));
        matrix = glm::rotate(matrix, glm::radians(RotationDegrees.x),
            glm::vec3(1.0F, 0.0F, 0.0F));

        return glm::scale(matrix, Scale);
    }

    bool CameraComponent::IsValid() const
    {
        return std::isfinite(FovDegrees) &&
            FovDegrees > 0.0F && FovDegrees < 180.0F &&
            std::isfinite(NearClip) && NearClip > 0.0F &&
            std::isfinite(FarClip) && FarClip > NearClip;
    }

    EntityID Scene::CreateEntity(
        std::string name,
        const TransformComponent& transform,
        std::shared_ptr<const Model> model,
        std::optional<CameraComponent> camera)
    {
        if (camera && !camera->IsValid())
            throw std::invalid_argument("Invalid camera settings");

        const EntityID id = m_NextID;
        m_Entities.push_back({
            id,
            std::move(name),
            transform,
            ModelComponent{std::move(model)},
            std::move(camera)
            });
        ++m_NextID;
        return id;
    }

    bool Scene::DestroyEntity(EntityID id)
    {
        const bool removed = std::erase_if(m_Entities, [id](const Entity& entity) {
            return entity.ID == id;
            }) != 0;

        if (removed && id == m_PrimaryCameraID)
            m_PrimaryCameraID = 0;
        if (removed && id == m_PlayerSpawnID)
            m_PlayerSpawnID = 0;

        return removed;
    }
    TransformComponent* Scene::FindTransform(EntityID id)
    {
        for (Entity& entity : m_Entities)
        {
            if (entity.ID == id)
                return &entity.Transform;
        }

        return nullptr;
    }
    ModelComponent* Scene::FindModel(EntityID id)
    {
        for (Entity& entity : m_Entities)
        {
            if (entity.ID == id && entity.RenderModel.Asset)
                return &entity.RenderModel;
        }
        return nullptr;
    }

    CameraComponent* Scene::FindCamera(EntityID id)
    {
        for (Entity& entity : m_Entities)
        {
            if (entity.ID == id && entity.Camera)
                return &*entity.Camera;
        }

        return nullptr;
    }

    const TerrainSettings* Scene::FindTerrain(EntityID id) const
    {
        for (const auto& entity : m_Entities)
            if (entity.ID == id && entity.Terrain)
                return &entity.Terrain->Settings;
        return nullptr;
    }

    bool Scene::SetTerrain(EntityID id, TerrainSettings settings)
    {
        if (id == m_PlayerSpawnID) return false;
        if (!settings.IsValid())
            return false;

        for (auto& entity : m_Entities)
        {
            if (entity.ID != id)
                continue;
            if (entity.BoxPhysics || (entity.RenderModel.Asset && !entity.Terrain))
                return false;

            settings.Heightmap = settings.Heightmap.lexically_normal();
            auto asset = BuildTerrainAsset(settings);
            entity.Terrain.emplace(TerrainComponent{std::move(settings), std::move(asset.Heights)});
            entity.RenderModel.Asset = std::move(asset.RenderModel);
            return true;
        }
        return false;
    }

    bool ShadowFilterSettings::IsValid() const
    {
        return (Quality == ShadowFilterQuality::Low || Quality == ShadowFilterQuality::Medium ||
            Quality == ShadowFilterQuality::High) && std::isfinite(Radius) && Radius >= 0 && Radius <= 8 &&
            (Mode == ShadowFilterMode::PCF || Mode == ShadowFilterMode::PCSS) &&
            std::isfinite(SourceRadius) && SourceRadius >= 0 && SourceRadius <= 10 &&
            std::isfinite(AngularRadiusDegrees) && AngularRadiusDegrees >= 0 && AngularRadiusDegrees <= 10 &&
            std::isfinite(MaxRadius) && MaxRadius >= 1 && MaxRadius <= 64 &&
            std::isfinite(SearchRadius) && SearchRadius >= 1 && SearchRadius <= 128;
    }

    bool DirectionalShadowSettings::IsValid() const
    {
        return std::isfinite(Center.x) && std::isfinite(Center.y) && std::isfinite(Center.z) &&
            std::isfinite(HalfExtent) && HalfExtent > 0.0F &&
            std::isfinite(Distance) && Distance > 0.0F &&
            std::isfinite(NearClip) && NearClip > 0.0F &&
            std::isfinite(FarClip) && FarClip > NearClip &&
            std::isfinite(MinBias) && MinBias >= 0.0F &&
            std::isfinite(SlopeBias) && SlopeBias >= 0.0F && Filter.IsValid() &&
            std::isfinite(ShadowDistance) && ShadowDistance > 0 &&
            std::isfinite(SplitLambda) && SplitLambda >= 0 && SplitLambda <= 1 &&
            std::isfinite(CascadeBlendRatio) && CascadeBlendRatio >= 0 && CascadeBlendRatio <= 0.3F &&
            std::isfinite(DistanceFadeRatio) && DistanceFadeRatio >= 0 && DistanceFadeRatio <= 0.5F &&
            std::isfinite(DepthPadding) && DepthPadding > 0 &&
            std::isfinite(TexelBias) && TexelBias >= 0 && TexelBias <= 10 &&
            std::isfinite(SlopeTexelBias) && SlopeTexelBias >= 0 && SlopeTexelBias <= 10 &&
            std::isfinite(MaxSoftnessWorld) && MaxSoftnessWorld >= 0 && MaxSoftnessWorld <= 5;
    }

    bool LocalShadowSettings::IsValid() const
    {
        return std::isfinite(NearClip) && NearClip > 0.0F &&
            std::isfinite(MinBias) && MinBias >= 0.0F &&
            std::isfinite(SlopeBias) && SlopeBias >= 0.0F && Filter.IsValid();
    }

    bool LightComponent::IsValid() const
    {
        return (Type == LightType::Directional || Type == LightType::Point || Type == LightType::Spot) &&
            glm::all(glm::greaterThanEqual(Color, glm::vec3(0.0F))) &&
            glm::all(glm::lessThanEqual(Color, glm::vec3(1.0F))) &&
            std::isfinite(Intensity) && Intensity >= 0.0F && Intensity <= MaxIntensity &&
            std::isfinite(Range) && Range > 0.0F && Shadows.IsValid() && LocalShadows.IsValid() &&
            (Type == LightType::Directional || !LocalShadows.Enabled || Range > LocalShadows.NearClip) &&
            std::isfinite(InnerAngleDegrees) && std::isfinite(OuterAngleDegrees) &&
            InnerAngleDegrees >= 0.0F && OuterAngleDegrees >= InnerAngleDegrees + 0.1F &&
            OuterAngleDegrees < 89.0F;
    }

    bool ReflectionProbeComponent::IsValid() const
    {
        return std::isfinite(CaptureFar) && CaptureFar > 0.1F &&
            std::isfinite(InnerRadius) && std::isfinite(OuterRadius) &&
            InnerRadius >= 0.0F && OuterRadius > InnerRadius;
    }

    ReflectionProbeComponent* Scene::FindReflectionProbe(EntityID id)
    {
        for (auto& entity : m_Entities)
            if (entity.ID == id && entity.ReflectionProbe)
                return &*entity.ReflectionProbe;
        return nullptr;
    }

    bool Scene::SetReflectionProbe(EntityID id, std::optional<ReflectionProbeComponent> probe)
    {
        if (probe && !probe->IsValid()) return false;
        for (auto& entity : m_Entities)
        {
            if (entity.ID != id) continue;
            entity.ReflectionProbe = std::move(probe);
            return true;
        }
        return false;
    }

    const Entity* Scene::SkySun() const
    {
        for (const auto& entity : m_Entities)
            if (entity.Light && entity.Light->Type == LightType::Directional &&
                entity.Light->Enabled && entity.Light->IsValid())
                return &entity;
        return nullptr;
    }

    LightComponent* Scene::FindLight(EntityID id)
    {
        for (auto& entity : m_Entities)
            if (entity.ID == id && entity.Light)
                return &*entity.Light;
        return nullptr;
    }

    bool Scene::SetLight(EntityID id, std::optional<LightComponent> light)
    {
        if (light && id == m_PlayerSpawnID) return false;
        if (light && !light->IsValid())
            return false;

        for (auto& entity : m_Entities)
        {
            if (entity.ID == id)
            {
                entity.Light = std::move(light);
                return true;
            }
        }
        return false;
    }

    bool NativeScriptComponent::IsValid() const
    {
        return Type == NativeScriptType::Rotate && std::isfinite(DegreesPerSecond);
    }

    NativeScriptComponent* Scene::FindNativeScript(EntityID id)
    {
        for (Entity& entity : m_Entities)
        {
            if (entity.ID == id && entity.NativeScript)
                return &*entity.NativeScript;
        }

        return nullptr;
    }

    bool Scene::SetNativeScript(EntityID id, std::optional<NativeScriptComponent> script)
    {
        if (script && id == m_PlayerSpawnID) return false;
        if (script && !script->IsValid())
            return false;

        for (Entity& entity : m_Entities)
        {
            if (entity.ID == id)
            {
                entity.NativeScript = std::move(script);
                return true;
            }
        }

        return false;
    }

    std::optional<std::size_t> AnimatorComponent::ResolveClip(const Model& model) const
    {
        if (!std::isfinite(PlaybackSpeed) || PlaybackSpeed <= 0.0F)
            return std::nullopt;
        return FindPlayableAnimationClip(model, ClipName);
    }

    const AnimatorComponent* Scene::FindAnimator(EntityID id) const
    {
        for (const auto& entity : m_Entities)
            if (entity.ID == id && entity.Animator) return &*entity.Animator;
        return nullptr;
    }

    bool Scene::SetAnimator(EntityID id, std::optional<AnimatorComponent> animator)
    {
        for (auto& entity : m_Entities)
        {
            if (entity.ID != id) continue;
            if (animator)
            {
                if (!entity.RenderModel.Asset) return false;
                const auto& model = *entity.RenderModel.Asset;
                if (id == m_PlayerSpawnID)
                {
                    if (!animator->StateMachine || !ValidatePlayerGroundMachine(*animator->StateMachine, model).empty())
                        return false;
                }
                else if (animator->StateMachine
                    ? !ValidateAnimationStateMachine(*animator->StateMachine, model).empty()
                    : !animator->ResolveClip(model)) return false;
            }
            entity.Animator = std::move(animator);
            return true;
        }
        return false;
    }

    bool BoxPhysicsComponent::IsValid() const
    {
        const auto unitInterval = [](float value) {
            return value >= 0.0F && value <= 1.0F;
        };
        if ((Body.Type != RigidBodyType::Static && Body.Type != RigidBodyType::Dynamic) ||
            !unitInterval(Body.Friction) || !unitInterval(Body.Restitution) ||
            !std::isfinite(Body.MassKg) || Body.MassKg < 0.0F)
            return false;

        for (int axis = 0; axis < 3; ++axis)
        {
            if (!std::isfinite(Collider.HalfExtents[axis]) ||
                Collider.HalfExtents[axis] <= 0.0F || !std::isfinite(Collider.Offset[axis]))
                return false;
        }
        return true;
    }

    BoxPhysicsComponent* Scene::FindBoxPhysics(EntityID id)
    {
        for (Entity& entity : m_Entities)
        {
            if (entity.ID == id && entity.BoxPhysics)
                return &*entity.BoxPhysics;
        }
        return nullptr;
    }

    bool Scene::SetBoxPhysics(EntityID id, std::optional<BoxPhysicsComponent> physics)
    {
        if (physics && id == m_PlayerSpawnID) return false;
        if (physics && !physics->IsValid())
            return false;

        for (Entity& entity : m_Entities)
        {
            if (entity.ID == id)
            {
                if (physics && entity.Terrain)
                    return false;
                entity.BoxPhysics = std::move(physics);
                return true;
            }
        }
        return false;
    }

    bool Scene::SetPrimaryCamera(EntityID id)
    {
        if (!FindCamera(id))
            return false;

        m_PrimaryCameraID = id;
        return true;
    }

    const Entity* Scene::PrimaryCamera() const
    {
        for (const Entity& entity : m_Entities)
        {
            if (entity.ID == m_PrimaryCameraID && entity.Camera)
                return &entity;
        }

        return nullptr;
    }

    bool Scene::SetPlayerSpawn(EntityID id)
    {
        if (id == 0)
        {
            m_PlayerSpawnID = 0;
            return true;
        }
        for (const auto& entity : m_Entities)
        {
            if (entity.ID == id && entity.RenderModel.Asset && !entity.Terrain && !entity.BoxPhysics &&
                !entity.Camera && !entity.Light && !entity.NativeScript &&
                (!entity.Animator || (entity.Animator->StateMachine &&
                    ValidatePlayerGroundMachine(*entity.Animator->StateMachine, *entity.RenderModel.Asset).empty())))
            {
                m_PlayerSpawnID = id;
                return true;
            }
        }
        return false;
    }

    const Entity* Scene::PlayerSpawn() const
    {
        for (const auto& entity : m_Entities)
            if (entity.ID == m_PlayerSpawnID) return &entity;
        return nullptr;
    }

    void Scene::Clear()
    {
        // 保留 ID 计数，避免旧的选中 ID 在清空后指向新实体。
        m_Entities.clear();
        m_Environment = {};
        m_PrimaryCameraID = 0;
        m_PlayerSpawnID = 0;
    }

} // namespace MyEngine
