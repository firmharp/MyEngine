// 文件职责：构造带林间小径、针叶树、林下植物和贴地雾的可编辑森林场景。
#include "ForestScene.h"
#include "DefaultScene.h"

#include <MyEngine/Renderer/Model.h>

#include <cmath>
#include <random>

namespace Sandbox {
    namespace {
        constexpr float GroundY = -2.0F;
        float PathCenter(float z)
        {
            // 与林间小路网格采用相同的中心曲线，留出相机和角色可通行的空间。
            return 1.7F * std::sin((z - 25.0F) * 0.065F) + 0.6F * std::sin(z * 0.14F);
        }
    }

    MyEngine::Scene CreateForestScene(const std::filesystem::path& assets,
        const std::shared_ptr<const MyEngine::Model>& backpack)
    {
        using namespace MyEngine;
        const auto model = [&](const char* path) { return std::make_shared<const Model>(assets / "models" / path); };
        auto scene = CreateDefaultScene(backpack, model("cube/cube.obj"), model("sphere/sphere.obj"),
            std::make_shared<Texture2D>(assets / "models/backpack/normal.png"));
        const auto ground = scene.Entities().front().ID;
        *scene.FindTransform(ground) = {.Position = {0.0F, GroundY, 0.0F}};
        *scene.FindModel(ground) = {.Asset = model("forest/floor.obj")};
        auto& collider = scene.FindBoxPhysics(ground)->Collider;
        collider.HalfExtents = {128.0F, 0.25F, 128.0F};
        collider.Offset.y = -0.25F;
        scene.CreateEntity("Woodland Trail", {.Position = {0.0F, GroundY + 0.018F, 0.0F}}, model("forest/trail.obj"));

        // 原有演示物体留在起点后方的空地，森林主视角朝向小径。
        scene.FindTransform(scene.Entities()[1].ID)->Position = {-2.0F, 0.5F, 30.0F};
        scene.FindTransform(scene.Entities()[2].ID)->Position = {2.0F, 1.2F, 30.0F};
        const auto sunID = scene.SkySun()->ID;
        scene.FindTransform(sunID)->RotationDegrees = {-27.0F, 135.0F, 0.0F};
        scene.FindTransform(sunID)->Position = {13.0F, 10.0F, 15.0F};
        auto& light = *scene.FindLight(sunID);
        light.Color = {1.0F, 0.88F, 0.69F};
        light.Intensity = 2.6F;
        light.Shadows.ShadowDistance = 94.0F;
        light.Shadows.SplitLambda = 0.78F;
        auto& environment = scene.Environment();
        environment.UseProceduralSky = true;
        environment.Intensity = 0.88F;
        environment.Fog = {.Enabled = true, .MatchProceduralSky = false,
            .Color = {0.25F, 0.36F, 0.45F}, .Density = 0.074F,
            .StartDistance = 4.5F, .BaseHeight = -1.65F, .HeightFalloff = 0.55F};
        const auto cameraID = scene.PrimaryCamera()->ID;
        *scene.FindTransform(cameraID) = {.Position = ForestViewPosition, .RotationDegrees = {-4.0F, 0.0F, 0.0F}};
        scene.FindCamera(cameraID)->FarClip = 195.0F;
        const auto metalSphere = scene.Entities()[5].ID;
        scene.FindTransform(metalSphere)->Position = {-3.6F, -1.05F, 33.0F};
        scene.SetReflectionProbe(metalSphere, ReflectionProbeComponent{});

        const auto pine = model("forest/pine.obj");
        const auto spruce = model("forest/spruce.obj");
        const auto fern = model("forest/fern.obj");
        const auto rock = model("forest/rock.obj");
        std::mt19937 random(73129);
        const auto between = [&](float low, float high) {
            return low + (high - low) * static_cast<float>(random() >> 8) / 16777216.0F;
        };
        const auto plant = [&](const char* name, const std::shared_ptr<const Model>& asset,
                               float x, float z, float size) {
            TransformComponent pose;
            pose.Position = {x, GroundY, z};
            pose.RotationDegrees.y = between(-180.0F, 180.0F);
            pose.Scale = {size * between(0.85F, 1.15F), size, size};
            scene.CreateEntity(name, pose, asset);
        };
        constexpr int cells = 36;
        constexpr float spacing = 7.0F;
        for (int row = 0; row < cells; ++row)
            for (int column = 0; column < cells; ++column)
            {
                const float x = (column - (cells - 1) * 0.5F) * spacing + between(-2.8F, 2.8F);
                const float z = (row - (cells - 1) * 0.5F) * spacing + between(-2.8F, 2.8F);
                if (std::abs(x - PathCenter(z)) < 2.5F || (std::abs(x) < 7.0F && std::abs(z - 31.0F) < 5.0F))
                    continue;
                const bool tall = between(0, 1) > 0.40F;
                plant(tall ? "Pine" : "Spruce", tall ? pine : spruce, x, z, between(0.61F, 1.3F));
                const float fernX = x + between(-1.9F, 1.9F);
                const float fernZ = z + between(-2.4F, 2.4F);
                if (std::abs(fernX - PathCenter(fernZ)) > 1.7F)
                    plant("Fern", fern, fernX, fernZ, between(0.5F, 1.35F));
            }
        for (int i = 0; i < 34; ++i)
        {
            // 在起始镜头和行走路线沿途补一层大小错落的前景植物。
            const float z = 25.0F - i * 1.65F;
            const float side = i % 2 == 0 ? -1.0F : 1.0F;
            const float x = PathCenter(z) + side * between(1.9F, 3.4F);
            plant("Trail Fern", fern, x, z, between(0.85F, 1.64F));
            if (i % 4 == 0)
                plant("Trail Pine", pine, x + side * 1.4F, z - 0.7F, between(0.9F, 1.22F));
        }
        for (int i = 0; i < 36; ++i)
        {
            const float z = between(-84.0F, 25.0F);
            const float side = i % 2 == 0 ? -1.0F : 1.0F;
            plant("Woodland Rock", rock, PathCenter(z) + side * between(2.2F, 9.0F), z, between(0.38F, 1.58F));
        }
        return scene;
    }
}
