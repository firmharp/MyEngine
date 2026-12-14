// 文件职责：实现默认场景和灯光预设，配置地面、动态背包、方向光、主相机和 IBL 测试球。
// 按模型包围盒生成背包碰撞盒，并为新灯光设置便于观察投影的位置、朝向和阴影参数。

#include "DefaultScene.h"
#include <MyEngine/Physics/PlayerController.h>
#include <MyEngine/Renderer/Model.h>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace Sandbox {
    std::shared_ptr<const MyEngine::Model> CreatePlayerCapsuleModel(const MyEngine::PlayerSettings& player)
    {
        constexpr int sides = 32;
        constexpr int capSegments = 8;
        constexpr float pi = std::numbers::pi_v<float>;
        std::vector<MyEngine::Vertex> vertices{{{0, 0, 0}, {0, -1, 0}}};
        const auto addRing = [&](float angle, float centerY) {
            for (int i = 0; i < sides; ++i)
            {
                const float yaw = 2.0F * pi * static_cast<float>(i) / sides;
                const glm::vec3 normal(std::cos(angle) * std::cos(yaw), std::sin(angle),
                    std::cos(angle) * std::sin(yaw));
                vertices.push_back({player.Radius * normal + glm::vec3(0, centerY, 0), normal});
            }
        };
        const float upperCenter = player.Height - player.Radius;
        for (int i = 1; i <= capSegments; ++i)
            addRing((static_cast<float>(i) / capSegments - 1.0F) * pi * 0.5F, player.Radius);
        for (int i = 0; i < capSegments; ++i)
            addRing(static_cast<float>(i) / capSegments * pi * 0.5F, upperCenter);

        const auto top = static_cast<std::uint32_t>(vertices.size());
        vertices.push_back({{0, player.Height, 0}, {0, 1, 0}});
        std::vector<std::uint32_t> indices;
        const auto ring = [](int row, int side) {
            return static_cast<std::uint32_t>(1 + row * sides + side % sides);
        };
        for (int i = 0; i < sides; ++i)
        {
            indices.insert(indices.end(), {0, ring(0, i), ring(0, i + 1)});
            for (int row = 0; row < 2 * capSegments - 1; ++row)
            {
                const auto lower = ring(row, i);
                const auto upper = ring(row + 1, i);
                const auto nextLower = ring(row, i + 1);
                const auto nextUpper = ring(row + 1, i + 1);
                indices.insert(indices.end(), {lower, upper, nextLower, nextLower, upper, nextUpper});
            }
            indices.insert(indices.end(), {top, ring(2 * capSegments - 1, i + 1), ring(2 * capSegments - 1, i)});
        }

        MyEngine::Material material;
        material.DiffuseTint = {0.95F, 0.25F, 0.05F};
        return MyEngine::Model::FromMesh(vertices, indices, std::move(material));
    }

    EditorLightPreset CreateEditorLightPreset(MyEngine::LightType type)
    {
        EditorLightPreset preset;
        preset.Light.Type = type;
        if (type == MyEngine::LightType::Directional)
        {
            preset.Pose.RotationDegrees = {-54, 34, 0};
            preset.Light.Intensity = 0.75F;
            preset.Light.Shadows.Enabled = true;
        }
        else
        {
            // 放在默认左侧背包的前上方，让地面能清楚接收到投影。
            preset.Pose.Position = {-3, 3, 3};
            if (type == MyEngine::LightType::Spot) preset.Pose.RotationDegrees = {-45, -15, 0};
            preset.Light.Intensity = 25;
            preset.Light.Range = 12;
            preset.Light.LocalShadows.Enabled = true;
            if (type == MyEngine::LightType::Point)
            {
                // 径向距离与透视投影深度尺度不同，点光保留稍大的偏移防止地面自阴影。
                preset.Light.LocalShadows.MinBias = 0.0005F;
                preset.Light.LocalShadows.SlopeBias = 0.005F;
            }
        }
        return preset;
    }
    MyEngine::Scene CreateDefaultScene(std::shared_ptr<const MyEngine::Model> backpack,
        std::shared_ptr<const MyEngine::Model> cube,
        std::shared_ptr<const MyEngine::Model> sphere,
        const std::shared_ptr<const MyEngine::Texture2D>& backpackNormal)
    {
        if (!backpack || !cube || !sphere)
            throw std::invalid_argument("Default scene requires backpack, cube and sphere models");
        MyEngine::Scene scene;
        MyEngine::TransformComponent floor;
        floor.Position.y = -2.25F;
        floor.Scale = {18.0F, 0.5F, 18.0F};
        const auto ground = scene.CreateEntity("Ground", floor, cube);
        scene.SetBoxPhysics(ground, MyEngine::BoxPhysicsComponent{});
        auto& material = scene.FindModel(ground)->Overrides;
        material.Shading = MyEngine::ShadingModel::PBR;
        material.DiffuseTint = glm::vec3(0.35F, 0.40F, 0.45F);
        material.Metallic = 0.0F;
        material.Roughness = 0.85F;

        // 碰撞盒保存在模型局部空间，PhysicsWorld 再应用实体缩放与旋转。
        MyEngine::BoxPhysicsComponent dynamic;
        dynamic.Body.Type = MyEngine::RigidBodyType::Dynamic;
        dynamic.Body.Friction = 0.8F;
        dynamic.Body.Restitution = 0.05F;
        // 以背包实际重量建模，包围盒的尺寸只决定碰撞范围和转动惯量分布。
        dynamic.Body.MassKg = 24.0F;
        dynamic.Collider.HalfExtents = (backpack->BoundsMax() - backpack->BoundsMin()) * 0.5F;
        dynamic.Collider.Offset = (backpack->BoundsMax() + backpack->BoundsMin()) * 0.5F;
        for (int i = 0; i < 2; ++i)
        {
            MyEngine::TransformComponent pose;
            pose.Position = {i == 0 ? -2.0F : 2.0F, i == 0 ? 0.5F : 1.2F, 0.0F};
            pose.Scale = glm::vec3(0.65F);
            pose.RotationDegrees.y = i == 0 ? 0.0F : 35.0F;
            const auto id = scene.CreateEntity(i == 0 ? "Backpack Left" : "Backpack Right", pose, backpack);
            scene.SetBoxPhysics(id, dynamic);
            // 两个背包共享网格，左侧示例用实体材质覆盖绑定法线图。
            auto& backpackMaterial = scene.FindModel(id)->Overrides;
            backpackMaterial.Shading = MyEngine::ShadingModel::PBR;
            if (i == 0)
                backpackMaterial.NormalMap = backpackNormal;
        }
        MyEngine::TransformComponent sun;
        sun.Position = {0.0F, 2.2F, 1.5F}; // 方向光位置仅用于编辑器标记。
        sun.RotationDegrees = {-54.0F, 34.0F, 0.0F};
        const auto id = scene.CreateEntity("Directional Light", sun);
        MyEngine::LightComponent light;
        light.Intensity = 2.0F;
        light.Shadows.Enabled = true;
        light.Shadows.UseCSM = true;
        light.Shadows.Center = {0.0F, -1.0F, 0.0F};
        light.Shadows.HalfExtent = 12.0F;
        light.Shadows.Distance = 30.0F;
        light.Shadows.FarClip = 70.0F;
        scene.SetLight(id, light);
        // SceneRuntime 要求主相机，保证默认场景可以直接点击 Play。
        MyEngine::TransformComponent camera;
        camera.Position = {0.0F, 1.5F, 10.0F};
        camera.RotationDegrees.x = -10.0F;
        const auto cameraID = scene.CreateEntity("Main Camera", camera, nullptr, MyEngine::CameraComponent{});
        scene.SetPrimaryCamera(cameraID);

        // 球体放在两个背包之间靠近相机的一侧，底部与地面贴合。
        constexpr float sphereRadius = 0.95F;
        MyEngine::TransformComponent spherePose;
        spherePose.Position = {0.0F, floor.Position.y + floor.Scale.y * 0.5F + sphereRadius, 1.4F};
        spherePose.Scale = glm::vec3(sphereRadius);
        const auto sphereID = scene.CreateEntity("Metal Sphere", spherePose, std::move(sphere));
        auto& sphereMaterial = scene.FindModel(sphereID)->Overrides;
        sphereMaterial.Shading = MyEngine::ShadingModel::PBR;
        sphereMaterial.DiffuseTint = glm::vec3(0.90F, 0.92F, 0.95F);
        sphereMaterial.Metallic = 1.0F;
        sphereMaterial.Roughness = 0.12F;
        return scene;
    }
}
