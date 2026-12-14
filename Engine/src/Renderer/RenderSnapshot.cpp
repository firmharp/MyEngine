// 文件职责：从场景提取相机、可绘制模型、变换、材质覆盖与有效灯光，生成一帧只读渲染输入。
// 处理灯光数量上限、单灯预览及默认灯光，并确保动态数据不借用实时组件地址。

#include <MyEngine/Renderer/RenderSnapshot.h>
#include <MyEngine/Renderer/Model.h>

#include <cmath>
#include <limits>
#include <stdexcept>

namespace MyEngine {

    namespace {
        glm::vec3 LightDirection(TransformComponent transform)
        {
            transform.Scale = glm::vec3(1.0F);
            // 方向光和聚光灯沿局部 -Z 发射。
            return -glm::vec3(transform.Matrix()[2]);
        }

        ProceduralSkyData BuildSky(const glm::vec3& lightDirection, const glm::vec3& radiance)
        {
            ProceduralSkyData sky;
            const float length = glm::length(lightDirection);
            if (std::isfinite(length) && length > 0.0001F)
                sky.Direction = -lightDirection / length;
            const float elevation = sky.Direction.y;
            const float daylight = glm::smoothstep(-0.16F, 0.32F, elevation);
            const float twilight = glm::smoothstep(-0.20F, 0.0F, elevation) *
                (1.0F - glm::smoothstep(0.02F, 0.32F, elevation));
            const glm::vec3 warmHorizon(0.55F, 0.14F, 0.032F);
            sky.Zenith = glm::mix(glm::vec3(0.003F, 0.006F, 0.022F), glm::vec3(0.065F, 0.28F, 0.70F), daylight);
            sky.Horizon = glm::mix(glm::vec3(0.011F, 0.018F, 0.048F), glm::vec3(0.48F, 0.68F, 0.90F), daylight)
                + warmHorizon * twilight;
            sky.Ground = glm::mix(glm::vec3(0.006F, 0.007F, 0.012F), glm::vec3(0.11F, 0.15F, 0.19F), daylight);
            const glm::vec3 sunTint = glm::mix(glm::vec3(1.0F, 0.36F, 0.10F), glm::vec3(1.0F),
                glm::smoothstep(0.0F, 0.45F, elevation));
            // 相同的颜色和亮度调制用于太阳圆盘与方向光。地平线以下停止直射。
            sky.Sun = radiance * sunTint * glm::smoothstep(0.0F, 0.22F, elevation);
            return sky;
        }
    }

    RenderSnapshot RenderSnapshot::Capture(
        const Scene& scene, const RenderCamera& camera,
        const RenderSettings& settings, std::uint64_t frameNumber,
        const std::unordered_map<EntityID, AnimationPlayback>* animations)
    {
        RenderSnapshot snapshot;
        snapshot.m_Camera = camera;
        snapshot.m_Settings = settings;
        snapshot.m_Environment = scene.Environment();
        if (settings.CaptureReflectionProbe)
            snapshot.m_Environment.Fog.Enabled = false; // 主视图对最终片元应用雾。
        snapshot.m_FrameNumber = frameNumber;
        snapshot.m_Items.reserve(scene.Entities().size());
        bool hasLightComponent = false;
        const Entity* sun = snapshot.m_Environment.UseProceduralSky ? scene.SkySun() : nullptr;
        if (sun)
            snapshot.m_Sky = BuildSky(LightDirection(sun->Transform), sun->Light->Color * sun->Light->Intensity);

        // 必须在场景更新完成后提取；Capture 期间不能并发修改同一 Scene。
        for (const auto& entity : scene.Entities())
        {
            // 灯实体通常没有模型，所以先提取灯光，再收集可绘制对象。
            if (entity.Light)
            {
                hasLightComponent = true;
                const auto& light = *entity.Light;
                if (light.Enabled && light.IsValid() &&
                    (settings.IsolatedLight == 0 || entity.ID == settings.IsolatedLight))
                {
                    const glm::vec3 radiance = light.Color * light.Intensity;
                    if (light.Type == LightType::Directional &&
                        snapshot.m_DirectionalLights.size() < MaxDirectionalLights)
                    {
                        const glm::vec3 direction = LightDirection(entity.Transform);
                        auto shadows = light.Shadows;
                        const glm::vec3 direct = &entity == sun ? snapshot.m_Sky.Sun : radiance;
                        if (&entity == sun && direct == glm::vec3(0.0F))
                            shadows.Enabled = false;
                        snapshot.m_DirectionalLights.push_back({direction, direct, direct, shadows});
                    }
                    else if (light.Type == LightType::Point && snapshot.m_PointLights.size() < MaxPointLights)
                    {
                        snapshot.m_PointLights.push_back({entity.Transform.Position, radiance, light.Range, light.LocalShadows});
                    }
                    else if (light.Type == LightType::Spot && snapshot.m_SpotLights.size() < MaxSpotLights)
                    {
                        const auto direction = LightDirection(entity.Transform);
                        snapshot.m_SpotLights.push_back({entity.Transform.Position, direction, radiance,
                            light.Range, light.InnerAngleDegrees, light.OuterAngleDegrees, light.LocalShadows});
                    }
                }
            }
            if (!settings.CaptureReflectionProbe && settings.IsolatedLight == 0 && entity.ReflectionProbe)
            {
                const auto& probe = *entity.ReflectionProbe;
                if (probe.Enabled && probe.IsValid() && probe.HasBakeAt(entity.Transform.Position))
                    snapshot.m_ReflectionProbes.push_back({entity.ID, entity.Transform.Position,
                        probe.InnerRadius, probe.OuterRadius, probe.BakedAsset});
            }
            if (!entity.RenderModel.Asset || !entity.RenderModel.Visible ||
                (settings.CaptureReflectionProbe && entity.ID == settings.ExcludeFromCapture))
                continue;

            if (settings.EnablePicking &&
                snapshot.m_Items.size() >= static_cast<std::size_t>(std::numeric_limits<int>::max()))
                throw std::runtime_error("Too many entities for picking");

            const auto& asset = entity.RenderModel.Asset;
            auto& item = snapshot.m_Items.emplace_back(
                entity.ID, entity.Transform.Matrix(), asset, entity.RenderModel.Overrides, std::nullopt);
            if (animations)
            {
                const auto found = animations->find(entity.ID);
                if (found != animations->end() && found->second.Asset == asset)
                    item.Pose = found->second.Pose;
            }
            if (!item.Pose) item.Pose = asset->DefaultPose();
            const auto& low = item.Pose ? item.Pose->Bounds.Min : asset->BoundsMin();
            const auto& high = item.Pose ? item.Pose->Bounds.Max : asset->BoundsMax();
            const auto center = glm::vec3(item.WorldTransform * glm::vec4((low + high) * 0.5F, 1.0F));
            const auto half = (high - low) * 0.5F;
            // 仿射变换的逐轴绝对值乘半边长，与变换八个角后重新包围等价。
            const auto extent = glm::abs(glm::vec3(item.WorldTransform[0])) * half.x +
                glm::abs(glm::vec3(item.WorldTransform[1])) * half.y +
                glm::abs(glm::vec3(item.WorldTransform[2])) * half.z;
            const auto padding = glm::vec3(0.0001F) * (glm::abs(center) + extent + 1.0F);
            item.WorldBounds = {center - extent - padding, center + extent + padding};
        }
        if (!hasLightComponent && settings.IsolatedLight == 0)
        {
            auto light = settings.DefaultLight;
            if (snapshot.m_Environment.UseProceduralSky)
            {
                snapshot.m_Sky = BuildSky(light.Direction, light.Diffuse);
                light.Diffuse = snapshot.m_Sky.Sun;
                light.Specular = BuildSky(light.Direction, light.Specular).Sun;
                if (light.Diffuse == glm::vec3(0.0F) && light.Specular == glm::vec3(0.0F))
                    light.Shadows.Enabled = false;
            }
            snapshot.m_DirectionalLights.push_back(light);
        }
        else if (!sun && snapshot.m_Environment.UseProceduralSky)
            snapshot.m_Sky = BuildSky(settings.DefaultLight.Direction, glm::vec3(0.0F));
        return snapshot;
    }

} // namespace MyEngine
