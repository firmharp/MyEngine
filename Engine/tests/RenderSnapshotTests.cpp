// 文件职责：使用真实模型与 OpenGL 像素读回验证快照隔离、资源生命周期、拾取和绘制状态恢复。
// 覆盖材质、PBR、HDR、地形、各类多灯阴影、PCF、PCSS、CSM 及场景格式兼容。

#include <MyEngine/Core/Log.h>
#include <MyEngine/Core/Window.h>
#include <MyEngine/Renderer/Framebuffer.h>
#include <MyEngine/Renderer/BloomPass.h>
#include <MyEngine/Renderer/Model.h>
#include <MyEngine/Renderer/CascadedShadows.h>
#include <MyEngine/Renderer/SceneRenderer.h>
#include <MyEngine/Renderer/ToneMapPass.h>
#include <MyEngine/Scene/SceneRuntime.h>
#include <MyEngine/Scene/SceneSerializer.h>

#include <glad/gl.h>
#include <glm/gtc/matrix_transform.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <stdexcept>

namespace {
    void Check(bool condition, const char* message)
    {
        if (!condition) throw std::runtime_error(message);
    }

    void WritePixelTexture(const std::filesystem::path& path, const std::array<char, 3>& rgb)
    {
        std::ofstream file(path, std::ios::binary);
        file << "P6\n1 1\n255\n";
        file.write(rgb.data(), rgb.size());
        Check(static_cast<bool>(file), "Could not write texture fixture");
    }

    template <typename T>
    std::vector<T> ReadColors(const MyEngine::Framebuffer& target, GLenum type)
    {
        std::vector<T> pixels(static_cast<std::size_t>(target.Width()) * target.Height() * 4);
        GLint previous = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
        glBindTexture(GL_TEXTURE_2D, target.ColorTextureID());
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, type, pixels.data());
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previous));
        return pixels;
    }

    void TestTerrain(const MyEngine::SceneRenderer& renderer, MyEngine::Framebuffer& target,
        const std::filesystem::path& scratch)
    {
        // 3×2 的 16 位灰度 PNG，两行采样均为 0、32768、65535。
        constexpr unsigned char image[] = {
            137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13,
            73, 72, 68, 82, 0, 0, 0, 3, 0, 0, 0, 2,
            16, 0, 0, 0, 0, 232, 143, 229, 133, 0, 0, 0,
            25, 73, 68, 65, 84, 120, 1, 1, 14, 0, 241, 255,
            0, 0, 0, 128, 0, 255, 255, 0, 0, 0, 128, 0,
            255, 255, 27, 122, 4, 253, 220, 191, 129, 184, 0, 0,
            0, 0, 73, 69, 78, 68, 174, 66, 96, 130,
        };
        const auto heightmap = scratch / "terrain.png";
        std::ofstream(heightmap, std::ios::binary).write(
            reinterpret_cast<const char*>(image), sizeof(image));

        const MyEngine::TerrainSettings settings{
            .Heightmap = heightmap, .CellSize = 1.0F, .HeightScale = 2.0F, .MetersPerTile = 2.0F};
        const auto mesh = MyEngine::BuildTerrainMesh(settings);
        const std::vector<std::uint32_t> expectedIndices{0, 3, 4, 0, 4, 1, 1, 4, 5, 1, 5, 2};
        Check(mesh.Vertices.size() == 6 && mesh.Indices == expectedIndices, "Terrain topology is incorrect");
        Check(std::abs(mesh.Vertices[1].Position.y - 2.0F * 32768.0F / 65535.0F) < 0.000001F &&
            mesh.Vertices[5].Position == glm::vec3(2.0F, 2.0F, 1.0F) &&
            mesh.Vertices[5].TexCoord == glm::vec2(1.0F, 0.5F),
            "Terrain 16-bit height, row layout or texture tiling is incorrect");
        for (const auto& vertex : mesh.Vertices)
            Check(vertex.Normal.x < 0.0F && vertex.Normal.y > 0.0F &&
                std::abs(glm::length(vertex.Normal) - 1.0F) < 0.00001F,
                "Terrain slope normals are incorrect");

        const auto demo = MyEngine::BuildTerrainMesh({});
        Check(demo.Vertices.size() == 128 * 128 && demo.Indices.size() == 127 * 127 * 6,
            "Built-in terrain did not generate the expected grid");

        MyEngine::Scene scene;
        const auto id = scene.CreateEntity("Terrain", {});
        Check(scene.SetTerrain(id, settings), "Could not create terrain entity");
        auto* model = scene.FindModel(id);
        const auto original = model->Asset;
        model->Overrides.DiffuseTint = glm::vec3(0.5F, 1.0F, 0.25F);

        auto invalid = settings;
        invalid.Heightmap = scratch / "missing.png";
        bool rejected = false;
        try
        {
            scene.SetTerrain(id, invalid);
        }
        catch (const std::runtime_error&)
        {
            rejected = true;
        }
        Check(rejected && model->Asset == original && scene.FindTerrain(id)->Heightmap == heightmap,
            "Failed terrain update replaced the existing asset");

        const auto file = scratch / "terrain.scene";
        MyEngine::SceneSerializer::Save(scene, file);
        const auto loaded = MyEngine::SceneSerializer::Load(file);
        const auto* restored = loaded.FindTerrain(id);
        Check(restored && restored->Heightmap == heightmap && restored->CellSize == settings.CellSize &&
            restored->HeightScale == settings.HeightScale && restored->MetersPerTile == settings.MetersPerTile,
            "Terrain scene settings were not restored");
        Check(loaded.Entities().front().RenderModel.Overrides.DiffuseTint == model->Overrides.DiffuseTint,
            "Terrain material override did not survive save and load");

        MyEngine::RenderCamera camera;
        camera.Position = {1.0F, 5.0F, 0.5F};
        camera.View = glm::lookAt(camera.Position, glm::vec3(1.0F, 0.0F, 0.5F), glm::vec3(0.0F, 0.0F, -1.0F));
        camera.Projection = glm::ortho(-2.0F, 2.0F, -2.0F, 2.0F, 0.1F, 10.0F);
        const auto snapshot = MyEngine::RenderSnapshot::Capture(loaded, camera, {}, 23);
        const auto result = renderer.Render(snapshot, target);
        Check(result.ResolvePickIndex(target.ReadPickIndex(64, 64)) == id,
            "Generated terrain did not render through the model picking path");
        Check(glGetError() == GL_NO_ERROR, "OpenGL error during terrain rendering");

        const auto legacyFile = scratch / "terrain-v7.scene";
        std::ofstream(legacyFile) << "MYENGINE_SCENE 7\n1\n"
            << "entity \"Terrain\" 0 0 0 0 0 0 1 1 1 \"\" 0 0 0 1 "
            << std::quoted(heightmap.generic_string()) << " 1 2 2 \"\" \"\" 0 0 0\n";
        const auto legacy = MyEngine::SceneSerializer::Load(legacyFile);
        Check(legacy.FindTerrain(1) && legacy.FindTerrain(1)->EnableCollision,
            "Terrain from a v7 scene should default to enabled collision");

        auto physicsScene = loaded;
        auto& terrainPose = *physicsScene.FindTransform(id);
        terrainPose.Position = {5.0F, 2.0F, -3.0F};
        terrainPose.RotationDegrees.y = 90.0F;
        terrainPose.Scale = {2.0F, 1.5F, 3.0F};
        const auto world = terrainPose.Matrix();

        auto physicsSettings = settings;
        physicsSettings.HeightScale = 0.4F;
        physicsSettings.EnableCollision = false;
        Check(physicsScene.SetTerrain(id, physicsSettings), "Could not prepare slope for collision test");
        const auto cameraID = physicsScene.CreateEntity("Camera", {}, nullptr, MyEngine::CameraComponent{});
        Check(physicsScene.SetPrimaryCamera(cameraID), "Could not set test camera");

        MyEngine::BoxPhysicsComponent box;
        box.Body.Type = MyEngine::RigidBodyType::Dynamic;
        box.Body.Friction = 1.0F;
        box.Collider.HalfExtents = glm::vec3(0.1F);
        const auto addBox = [&](const char* name, float localZ) {
            MyEngine::TransformComponent pose;
            pose.Position = glm::vec3(world * glm::vec4(1.25F, 0.0F, localZ, 1.0F));
            pose.Position.y += 4.0F;
            const auto bodyID = physicsScene.CreateEntity(name, pose);
            Check(physicsScene.SetBoxPhysics(bodyID, box), "Could not add falling box");
            return bodyID;
        };
        const auto inside = addBox("On slope", 0.5F);
        const auto outside = addBox("Outside terrain", 1.4F);

        const auto disabledFile = scratch / "terrain-disabled.scene";
        MyEngine::SceneSerializer::Save(physicsScene, disabledFile);
        physicsScene = MyEngine::SceneSerializer::Load(disabledFile);
        Check(physicsScene.FindTerrain(id) && !physicsScene.FindTerrain(id)->EnableCollision,
            "Disabled collision was not restored from v8");

        const auto simulate = [&](bool expectCollision) {
            MyEngine::SceneRuntime runtime;
            runtime.Start(physicsScene, {});
            for (int i = 0; i < 240; ++i)
                runtime.Update(MyEngine::Timestep(1.0F / 60.0F));
            for (const auto& entity : runtime.ActiveScene()->Entities())
            {
                if (entity.ID == inside)
                {
                    // 在 x=1.25 处，坡面世界高度约 2.375，盒中心还要加半高。
                    const float y = entity.Transform.Position.y;
                    Check(expectCollision ? std::abs(y - 2.475F) < 0.06F : y < -10.0F,
                        "Falling box did not match the terrain surface or collision switch");
                }
                if (entity.ID == outside)
                    Check(entity.Transform.Position.y < -10.0F, "Heightfield padding produced an invisible floor");
            }
            runtime.Stop();
            Check(physicsScene.FindTransform(inside)->Position.y == 6.0F, "Play changed the editor scene");
        };
        simulate(false);
        physicsSettings.EnableCollision = true;
        Check(physicsScene.SetTerrain(id, physicsSettings), "Could not enable terrain collision");
        // 模拟图片在编辑后被修改，运行时仍应使用生成当前网格时保存的高度采样。
        std::ofstream(heightmap, std::ios::binary | std::ios::trunc) << "invalid image";
        simulate(true);
    }

    void TestShadows(const MyEngine::SceneRenderer& renderer,
        const std::shared_ptr<const MyEngine::Model>& quad, const std::filesystem::path& scratch)
    {
        MyEngine::Scene scene;
        MyEngine::TransformComponent groundPose;
        groundPose.Scale = {6, 6, 1};
        const auto ground = scene.CreateEntity("Receiver", groundPose, quad);
        MyEngine::TransformComponent blockerPose;
        blockerPose.Position.z = 1;
        const auto blocker = scene.CreateEntity("Blocker", blockerPose, quad);
        MyEngine::TransformComponent sunPose;
        sunPose.RotationDegrees.y = 45;
        const auto sun = scene.CreateEntity("Shadow light", sunPose);
        MyEngine::LightComponent light;
        light.Shadows.Enabled = true;
        light.Shadows.HalfExtent = 5;
        Check(scene.SetLight(sun, light), "Could not create shadow light");
        MyEngine::RenderCamera camera;
        camera.Position = {0, 0, 5};
        camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0, 1, 0));
        camera.Projection = glm::ortho(-3.0F, 3.0F, -3.0F, 3.0F, 0.1F, 20.0F);
        MyEngine::RenderSettings settings;
        settings.AmbientLight = glm::vec3(0.2F);
        MyEngine::Framebuffer target(128, 128, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
        const auto shadowed = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 50);
        (void)renderer.Render(shadowed, target);
        const auto dark = ReadColors<float>(target, GL_FLOAT);
        scene.FindLight(sun)->Shadows.Enabled = false;
        const auto render = [&]() {
            const auto frame = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 51);
            (void)renderer.Render(frame, target);
            return ReadColors<float>(target, GL_FLOAT);
        };
        const auto bright = render();
        int shaded = 0;
        for (std::size_t i = 0; i < dark.size(); i += 4)
            if (bright[i] - dark[i] > 0.1F)
            {
                ++shaded;
                Check(dark[i] >= 0.199F, "Directional shadow removed ambient lighting");
            }
        Check(shaded > 30, "Occluder did not cast a visible directional shadow");
        (void)renderer.Render(shadowed, target);
        const auto frozen = ReadColors<float>(target, GL_FLOAT);
        Check(frozen == dark, "Shadow settings in snapshot changed after editing the scene");
        Check(target.ReadPickIndex(20, 64) >= 0, "Shadow pass broke picking");

        scene.FindModel(ground)->Overrides.Shading = MyEngine::ShadingModel::PBR;
        scene.FindModel(ground)->Overrides.Roughness = 0.8F;
        const auto pbrBright = render();
        scene.FindLight(sun)->Shadows.Enabled = true;
        const auto pbrDark = render();
        int pbrShaded = 0;
        for (std::size_t i = 0; i < pbrDark.size(); i += 4)
        {
            Check(std::isfinite(pbrDark[i]), "Shadowed PBR generated non-finite pixels");
            if (pbrBright[i] - pbrDark[i] > 0.05F) ++pbrShaded;
        }
        Check(pbrShaded > 30, "PBR did not receive shadows");
        scene.DestroyEntity(blocker);
        const auto unblocked = render();
        int recovered = 0;
        for (std::size_t i = 0; i < pbrDark.size(); i += 4)
            if (unblocked[i] - pbrDark[i] > 0.05F) ++recovered;
        Check(recovered > 30, "Removing occluder retained stale shadow depth");

        // 光源竖直向下时 lookAt 的备用 up 方向也必须可用。
        scene.FindTransform(sun)->RotationDegrees = {-90, 0, 0};
        render();
        const auto file = scratch / "shadow.scene";
        MyEngine::SceneSerializer::Save(scene, file);
        auto loaded = MyEngine::SceneSerializer::Load(file);
        const auto* restored = loaded.Entities().back().Light ? &*loaded.Entities().back().Light : nullptr;
        Check(restored && restored->Shadows.Enabled && restored->Shadows.HalfExtent == 5 &&
            restored->Shadows.MinBias == light.Shadows.MinBias, "Shadow settings round trip failed");
        auto invalid = light;
        invalid.Shadows.FarClip = invalid.Shadows.NearClip;
        Check(!invalid.IsValid(), "Invalid shadow clipping range accepted");

        const auto legacyFile = scratch / "shadow-legacy.scene";
        const auto writeLight = [&](int version, const char* fields) {
            std::ofstream(legacyFile) << "MYENGINE_SCENE " << version << "\n1\n"
                << "entity \"Sun\" 0 0 0 0 0 0 1 1 1 \"\" 0 0 0 0 \"\" \"\" 0 0 0 0 0 "
                << "1 0 1 1 1 1 1 5 " << fields << '\n';
        };
        writeLight(9, "");
        const auto oldScene = MyEngine::SceneSerializer::Load(legacyFile);
        Check(oldScene.Entities().front().Light && !oldScene.Entities().front().Light->Shadows.Enabled,
            "Legacy v9 light unexpectedly enabled shadows");
        writeLight(10, "1 0 0 0 20 40 .1 100 .0005 .005");
        const auto v10 = MyEngine::SceneSerializer::Load(legacyFile);
        Check(v10.Entities().front().Light->Shadows.Enabled &&
            !v10.Entities().front().Light->LocalShadows.Enabled, "Legacy v10 shadow defaults changed");
        for (const char* fields : {"2 0 0 0 20 40 .1 100 .0005 .005",
            "1 0 0 0 -20 40 .1 100 .0005 .005", "1 0 0 0 20 40 10 1 .0005 .005"})
        {
            writeLight(10, fields);
            bool rejected = false;
            try { (void)MyEngine::SceneSerializer::Load(legacyFile); }
            catch (const std::runtime_error&) { rejected = true; }
            Check(rejected, "Malformed shadow scene accepted");
        }

        // ShadowMap 必须恢复自己的深度、裁剪、剔除和视口状态。
        MyEngine::ShadowMap map(32);
        glViewport(3, 4, 100, 90);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_GREATER);
        glEnable(GL_SCISSOR_TEST);
        glEnable(GL_CULL_FACE);
        glEnable(GL_POLYGON_OFFSET_FILL);
        map.Begin();
        map.End();
        GLint viewport[4]{}, depthFunc = 0;
        GLboolean depthWrite = GL_TRUE;
        glGetIntegerv(GL_VIEWPORT, viewport);
        glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrite);
        Check(!glIsEnabled(GL_DEPTH_TEST) && !depthWrite && depthFunc == GL_GREATER &&
            glIsEnabled(GL_SCISSOR_TEST) && glIsEnabled(GL_CULL_FACE) &&
            glIsEnabled(GL_POLYGON_OFFSET_FILL) && viewport[0] == 3 && viewport[2] == 100,
            "Shadow pass leaked OpenGL state");
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_POLYGON_OFFSET_FILL);
        Check(glGetError() == GL_NO_ERROR, "OpenGL error in shadow tests");
    }

    void TestLocalShadows(const MyEngine::SceneRenderer& renderer,
        const std::shared_ptr<const MyEngine::Model>& quad, const std::filesystem::path& scratch)
    {
        for (const auto type : {MyEngine::LightType::Point, MyEngine::LightType::Spot})
        {
            MyEngine::Scene scene;
            MyEngine::TransformComponent pose;
            pose.Scale = {6, 6, 1};
            const auto receiver = scene.CreateEntity("Receiver", pose, quad);
            pose = {};
            pose.Position.z = 1;
            const auto blocker = scene.CreateEntity("Blocker", pose, quad);
            pose.Position = {1.5F, 0, 3};
            pose.RotationDegrees.y = 26.565F;
            const auto lamp = scene.CreateEntity("Local light", pose);
            MyEngine::LightComponent light;
            light.Type = type;
            light.Range = 10;
            light.Intensity = 4;
            light.OuterAngleDegrees = 45;
            light.LocalShadows.MinBias = 0.0001F;
            light.LocalShadows.SlopeBias = 0.0005F;
            Check(scene.SetLight(lamp, light), "Could not set local light");
            MyEngine::RenderCamera camera;
            camera.Position = {0, 0, 5};
            camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0, 1, 0));
            camera.Projection = glm::ortho(-3.0F, 3.0F, -3.0F, 3.0F, 0.1F, 20.0F);
            MyEngine::RenderSettings settings;
            settings.AmbientLight = glm::vec3(0.15F);
            MyEngine::Framebuffer hdr(128, 128, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
            const auto render = [&]() {
                const auto frame = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 70);
                const auto result = renderer.Render(frame, hdr);
                Check(result.ResolvePickIndex(hdr.ReadPickIndex(20, 64)) == receiver,
                    "Local shadow broke picking");
                return ReadColors<float>(hdr, GL_FLOAT);
            };
            for (auto mode : {MyEngine::ShadingModel::Phong, MyEngine::ShadingModel::PBR})
            {
                scene.FindModel(receiver)->Overrides.Shading = mode;
                scene.FindModel(receiver)->Overrides.Roughness = 0.8F;
                scene.FindLight(lamp)->LocalShadows.Enabled = false;
                const auto bright = render();
                scene.FindLight(lamp)->LocalShadows.Enabled = true;
                const auto dark = render();
                int shaded = 0;
                for (std::size_t i = 0; i < dark.size(); i += 4)
                {
                    Check(std::isfinite(dark[i]) && dark[i] >= 0.149F,
                        "Local shadow removed ambient or produced non-finite values");
                    if (bright[i] - dark[i] > 0.05F) ++shaded;
                }
                Check(shaded > 20, type == MyEngine::LightType::Point ?
                    "Point shadow did not obscure receiver" : "Spot shadow did not obscure receiver");
            }
            const auto frozen = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 71);
            const auto before = render();
            const auto path = scratch / "local.scene";
            MyEngine::SceneSerializer::Save(scene, path);
            const auto loaded = MyEngine::SceneSerializer::Load(path);
            const auto& restored = *loaded.Entities().back().Light;
            Check(restored.Type == type && restored.LocalShadows.Enabled && restored.Range == 10 &&
                restored.LocalShadows.MinBias == light.LocalShadows.MinBias &&
                restored.OuterAngleDegrees == light.OuterAngleDegrees,
                "Local light/shadow v11 round trip failed");

            // 三种阴影同时开启：新增绿光和蓝光不能改变原灯的红色通道。
            const auto other = scene.CreateEntity("Other local light", *scene.FindTransform(lamp));
            auto otherLight = *scene.FindLight(lamp);
            otherLight.Type = type == MyEngine::LightType::Point ? MyEngine::LightType::Spot : MyEngine::LightType::Point;
            otherLight.Color = {0, 1, 0};
            Check(scene.SetLight(other, otherLight), "Could not set simultaneous local shadow");
            MyEngine::TransformComponent sunPose;
            sunPose.RotationDegrees.y = 45;
            const auto sun = scene.CreateEntity("Blue sun", sunPose);
            MyEngine::LightComponent sunLight;
            sunLight.Color = {0, 0, 1};
            sunLight.Shadows.Enabled = true;
            Check(scene.SetLight(sun, sunLight), "Could not set simultaneous directional shadow");
            const auto combined = render();
            int greenAdded = 0, blueAdded = 0;
            for (std::size_t i = 0; i < before.size(); i += 4)
            {
                Check(std::abs(combined[i] - before[i]) < 0.003F,
                    "Other shadow maps contaminated the original light");
                if (combined[i + 1] - before[i + 1] > 0.05F) ++greenAdded;
                if (combined[i + 2] - before[i + 2] > 0.05F) ++blueAdded;
            }
            Check(greenAdded > 30 && blueAdded > 30, "Simultaneous lights failed to contribute");
            scene.DestroyEntity(other);
            scene.DestroyEntity(sun);
            scene.DestroyEntity(blocker);
            const auto unblocked = render();
            int recovered = 0;
            for (std::size_t i = 0; i < before.size(); i += 4)
                if (unblocked[i] - before[i] > 0.05F) ++recovered;
            Check(recovered > 20, "Local shadow retained removed occluder");
            (void)renderer.Render(frozen, hdr);
            Check(ReadColors<float>(hdr, GL_FLOAT) == before, "Local shadow snapshot isolation failed");
            if (type == MyEngine::LightType::Spot)
            {
                // 转向背离接收面的方向，光锥外只能保留环境光。
                scene.FindTransform(lamp)->RotationDegrees.y = 180;
                const auto away = render();
                Check(std::abs(away[(64 * 128 + 64) * 4] - 0.15F) < 0.002F,
                    "Spot illuminated outside its cone");
            }
            scene.FindTransform(lamp)->Position.z = 100;
            const auto far = render();
            Check(std::abs(far[(64 * 128 + 64) * 4] - 0.15F) < 0.002F,
                "Local light ignored range");
            scene.FindLight(lamp)->Enabled = false;
            render();
        }
        // 六个方向分别放一块距光源 2 米的面，验证实际绘制的径向深度。
        {
            MyEngine::Scene shell;
            const glm::vec3 positions[] = {{2,0,0}, {-2,0,0}, {0,2,0}, {0,-2,0}, {0,0,2}, {0,0,-2}};
            const glm::vec3 rotations[] = {{0,-90,0}, {0,90,0}, {90,0,0}, {-90,0,0}, {0,180,0}, {0,0,0}};
            for (int face = 0; face < 6; ++face)
            {
                MyEngine::TransformComponent pose;
                pose.Position = positions[face];
                pose.RotationDegrees = rotations[face];
                shell.CreateEntity("Face", pose, quad);
            }
            const auto lamp = shell.CreateEntity("Point", {});
            MyEngine::LightComponent light;
            light.Type = MyEngine::LightType::Point;
            light.Range = 10;
            light.LocalShadows.Enabled = true;
            Check(shell.SetLight(lamp, light), "Could not set radial depth fixture");
            MyEngine::RenderCamera camera;
            camera.Position = {0, 0, 5};
            camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0, 1, 0));
            camera.Projection = glm::perspective(glm::radians(60.0F), 1.0F, 0.1F, 20.0F);
            MyEngine::Framebuffer target(32, 32);
            (void)renderer.Render(MyEngine::RenderSnapshot::Capture(shell, camera, {}, 75), target);
            glActiveTexture(GL_TEXTURE4);
            GLint layers = 0;
            glGetTexLevelParameteriv(GL_TEXTURE_2D_ARRAY, 0, GL_TEXTURE_DEPTH, &layers);
            Check(layers >= 6, "Point shadow array is missing faces");
            std::vector<float> facePixels(static_cast<std::size_t>(1024) * 1024 * layers);
            glGetTexImage(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT, GL_FLOAT, facePixels.data());
            for (int face = 0; face < 6; ++face)
                Check(std::abs(facePixels[face * 1024 * 1024 + 512 * 1024 + 512] - 0.2F) < 0.001F,
                    "Point shadow face used incorrect view or non-radial depth");
        }
        // 六个立方体面必须独立附着、清除、采样，不能重复写入同一面。
        MyEngine::ShadowMap cube(16, true);
        for (int face = 0; face < 6; ++face)
        {
            cube.Begin(face);
            const float depth = (face + 1) / 8.0F;
            glClearBufferfv(GL_DEPTH, 0, &depth);
            cube.End();
        }
        cube.Bind(4);
        std::array<float, 16 * 16> pixels{};
        for (int face = 0; face < 6; ++face)
        {
            glGetTexImage(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_DEPTH_COMPONENT, GL_FLOAT, pixels.data());
            Check(std::abs(pixels[0] - (face + 1) / 8.0F) < 0.0001F, "Cube shadow face attachment is incorrect");
        }
        auto invalid = MyEngine::LightComponent{};
        invalid.Type = MyEngine::LightType::Spot;
        invalid.InnerAngleDegrees = invalid.OuterAngleDegrees;
        Check(!invalid.IsValid(), "Degenerate spotlight cone accepted");
        invalid = {};
        invalid.Type = MyEngine::LightType::Point;
        invalid.LocalShadows.Enabled = true;
        invalid.LocalShadows.NearClip = invalid.Range;
        Check(!invalid.IsValid(), "Invalid local shadow near clip accepted");
        const auto badFile = scratch / "local-invalid.scene";
        for (const char* fields : {"15 15 1 .1 .0005 .005", "15 90 1 .1 .0005 .005",
            "15 25 2 .1 .0005 .005", "15 25 1 5 .0005 .005", "15 25 1 .1 -.1 .005"})
        {
            std::ofstream(badFile) << "MYENGINE_SCENE 11\n1\n"
                << "entity \"Spot\" 0 0 0 0 0 0 1 1 1 \"\" 0 0 0 0 \"\" \"\" 0 0 0 0 0 "
                << "1 2 1 1 1 1 1 5 0 0 0 0 20 40 .1 100 .0005 .005 " << fields << '\n';
            bool rejected = false;
            try { (void)MyEngine::SceneSerializer::Load(badFile); }
            catch (const std::runtime_error&) { rejected = true; }
            Check(rejected, "Malformed v11 spotlight accepted");
        }
        Check(glGetError() == GL_NO_ERROR, "OpenGL error in local shadow tests");
    }

    void TestMultipleShadows(const MyEngine::SceneRenderer& renderer,
        const std::shared_ptr<const MyEngine::Model>& quad)
    {
        for (auto type : {MyEngine::LightType::Directional, MyEngine::LightType::Point, MyEngine::LightType::Spot})
        {
            MyEngine::Scene scene;
            MyEngine::TransformComponent pose;
            pose.Scale = {6, 6, 1};
            const auto ground = scene.CreateEntity("Receiver", pose, quad);
            scene.FindModel(ground)->Overrides.Shading = MyEngine::ShadingModel::PBR;
            scene.FindModel(ground)->Overrides.Roughness = 0.8F;
            pose = {};
            pose.Position.z = 1;
            scene.CreateEntity("Blocker", pose, quad);
            MyEngine::EntityID lights[2]{};
            for (int i = 0; i < 2; ++i)
            {
                pose.Position = {i == 0 ? 1.5F : -1.5F, 0, 3};
                pose.RotationDegrees.y = i == 0 ? 26.565F : -26.565F;
                lights[i] = scene.CreateEntity("Light", pose);
                MyEngine::LightComponent light;
                light.Type = type;
                light.Color = i == 0 ? glm::vec3(1,0,0) : glm::vec3(0,1,0);
                light.Intensity = 4;
                light.Range = 10;
                light.OuterAngleDegrees = 45;
                light.LocalShadows.MinBias = 0.0001F;
                light.LocalShadows.SlopeBias = 0.0005F;
                light.Shadows.MinBias = 0.0001F;
                light.Shadows.SlopeBias = 0.0005F;
                light.Shadows.HalfExtent = 5;
                light.Shadows.UseCSM = type == MyEngine::LightType::Directional;
                light.Shadows.Filter.Radius = i == 0 ? 2.0F : 5.0F;
                light.Shadows.Filter.Quality = i == 0 ? MyEngine::ShadowFilterQuality::Low : MyEngine::ShadowFilterQuality::High;
                light.Shadows.Filter.Mode = i == 0 ? MyEngine::ShadowFilterMode::PCF : MyEngine::ShadowFilterMode::PCSS;
                light.LocalShadows.Filter = light.Shadows.Filter;
                Check(scene.SetLight(lights[i], light), "Could not create multiple-shadow fixture");
            }
            const auto enable = [&](int index, bool enabled) {
                auto* light = scene.FindLight(lights[index]);
                light->Shadows.Enabled = enabled;
                light->LocalShadows.Enabled = enabled;
            };
            MyEngine::RenderCamera camera;
            camera.Position = {0,0,5};
            camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0,1,0));
            camera.Projection = glm::ortho(-3.0F,3.0F,-3.0F,3.0F,0.1F,20.0F);
            MyEngine::RenderSettings settings;
            settings.AmbientLight = glm::vec3(0.15F);
            MyEngine::Framebuffer target(128,128, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
            const auto render = [&]() {
                const auto frame = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 80);
                const auto result = renderer.Render(frame, target);
                Check(result.ResolvePickIndex(target.ReadPickIndex(20,64)) == ground, "Multi-light shadow broke picking");
                return ReadColors<float>(target, GL_FLOAT);
            };
            const auto bright = render();
            enable(0, true);
            const auto redOnly = render();
            enable(0, false);
            enable(1, true);
            const auto greenOnly = render();
            enable(0, true);
            const auto both = render();
            const auto frozen = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 81);
            int redShadow = 0, greenShadow = 0;
            for (std::size_t i = 0; i < bright.size(); i += 4)
            {
                if (bright[i] - both[i] > 0.05F) ++redShadow;
                if (bright[i+1] - both[i+1] > 0.05F) ++greenShadow;
                Check(std::abs(both[i] - redOnly[i]) < 0.003F &&
                    std::abs(both[i+1] - greenOnly[i+1]) < 0.003F &&
                    std::abs(redOnly[i+1] - bright[i+1]) < 0.003F,
                    "Independent light shadow layers contaminated one another");
            }
            Check(redShadow > 20 && greenShadow > 20, "Two same-type lights did not both cast shadows");
            scene.DestroyEntity(lights[0]);
            const auto removed = render();
            for (std::size_t i = 0; i < both.size(); i += 4)
                Check(std::abs(removed[i+1] - both[i+1]) < 0.003F && std::abs(removed[i] - 0.15F) < 0.003F,
                    "Deleting first light broke layer reassignment");
            (void)renderer.Render(frozen, target);
            Check(ReadColors<float>(target, GL_FLOAT) == both, "Old multi-shadow snapshot changed");
            scene.FindLight(lights[1])->Enabled = false;
            const auto dark = render();
            Check(std::abs(dark[(64*128+64)*4+1] - 0.15F) < 0.003F,
                "Disabled light retained stale shadow illumination");
        }
        Check(glGetError() == GL_NO_ERROR, "OpenGL error during multiple shadow rendering");
    }

    void TestAdjustablePCF(const MyEngine::SceneRenderer& renderer,
        const std::shared_ptr<const MyEngine::Model>& quad, const std::filesystem::path& scratch)
    {
        for (auto type : {MyEngine::LightType::Directional, MyEngine::LightType::Point, MyEngine::LightType::Spot})
        {
            MyEngine::Scene scene;
            MyEngine::TransformComponent pose;
            pose.Scale = {6,6,1};
            const auto ground = scene.CreateEntity("Receiver", pose, quad);
            pose = {};
            pose.Position.z = 1;
            scene.CreateEntity("Blocker", pose, quad);
            pose.Position = {1.5F,0,3};
            pose.RotationDegrees.y = 26.565F;
            const auto lamp = scene.CreateEntity("Filtered light", pose);
            MyEngine::LightComponent light;
            light.Type = type;
            light.Intensity = 4;
            light.Range = 10;
            light.OuterAngleDegrees = 45;
            light.Shadows.Enabled = true;
            light.Shadows.HalfExtent = 5;
            light.LocalShadows.Enabled = true;
            Check(scene.SetLight(lamp, light), "Could not set PCF light");
            auto& filter = type == MyEngine::LightType::Directional ?
                scene.FindLight(lamp)->Shadows.Filter : scene.FindLight(lamp)->LocalShadows.Filter;
            MyEngine::RenderCamera camera;
            camera.Position = {0,0,5};
            camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0,1,0));
            camera.Projection = glm::ortho(-3.0F,3.0F,-3.0F,3.0F,0.1F,20.0F);
            MyEngine::Framebuffer target(128,128, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
            const auto render = [&]() {
                const auto frame = MyEngine::RenderSnapshot::Capture(scene, camera, {}, 100);
                const auto result = renderer.Render(frame, target);
                Check(result.ResolvePickIndex(target.ReadPickIndex(20,64)) == ground, "PCF broke picking");
                auto colors = ReadColors<float>(target, GL_FLOAT);
                for (float value : colors) Check(std::isfinite(value), "Non-finite PCF output");
                return colors;
            };
            const auto difference = [](const auto& a, const auto& b) {
                float sum = 0;
                for (std::size_t i = 0; i < a.size(); ++i) sum += std::abs(a[i] - b[i]);
                return sum;
            };
            filter.Enabled = false;
            const auto hard = render();
            filter.Enabled = true;
            filter.Radius = 0;
            Check(render() == hard, "Zero PCF radius must match disabled filtering");
            filter.Radius = 2;
            filter.Quality = MyEngine::ShadowFilterQuality::High;
            const auto small = render();
            filter.Radius = 8;
            filter.Quality = MyEngine::ShadowFilterQuality::Low;
            const auto low = render();
            filter.Quality = MyEngine::ShadowFilterQuality::Medium;
            const auto medium = render();
            filter.Quality = MyEngine::ShadowFilterQuality::High;
            const auto high = render();
            Check(difference(hard, high) > 0.01F && difference(small, high) > 0.01F,
                "PCF radius did not change real GPU output");
            Check(difference(low, medium) > 0.01F && difference(medium, high) > 0.01F,
                "PCF quality did not change real GPU output");
            const auto frozen = MyEngine::RenderSnapshot::Capture(scene, camera, {}, 101);
            const auto file = scratch / "pcf.scene";
            MyEngine::SceneSerializer::Save(scene, file);
            const auto loaded = MyEngine::SceneSerializer::Load(file);
            const auto& restored = *loaded.Entities().back().Light;
            const auto& savedFilter = type == MyEngine::LightType::Directional ?
                restored.Shadows.Filter : restored.LocalShadows.Filter;
            Check(savedFilter.Enabled && savedFilter.Radius == 8 &&
                savedFilter.Quality == MyEngine::ShadowFilterQuality::High, "PCF settings round trip failed");
            filter.Enabled = false;
            (void)renderer.Render(frozen, target);
            Check(ReadColors<float>(target, GL_FLOAT) == high, "Editing PCF changed old snapshot");
        }
        MyEngine::ShadowFilterSettings invalid;
        invalid.Radius = -1;
        Check(!invalid.IsValid(), "Negative PCF radius accepted");
        invalid.Radius = std::numeric_limits<float>::quiet_NaN();
        Check(!invalid.IsValid(), "NaN PCF radius accepted");
        invalid.Radius = 1;
        invalid.Quality = static_cast<MyEngine::ShadowFilterQuality>(3);
        Check(!invalid.IsValid(), "Unknown PCF quality accepted");
        const auto legacyFile = scratch / "pcf-legacy.scene";
        const auto write = [&](int version, const char* fields) {
            std::ofstream(legacyFile) << "MYENGINE_SCENE " << version << "\n1\n"
                << "entity \"Spot\" 0 0 0 0 0 0 1 1 1 \"\" 0 0 0 0 \"\" \"\" 0 0 0 0 0 "
                << "1 2 1 1 1 1 1 5 0 0 0 0 20 40 .1 100 .0005 .005 15 25 1 .1 .0001 .0005 "
                << fields << '\n';
        };
        write(11, "");
        const auto legacy = MyEngine::SceneSerializer::Load(legacyFile);
        const auto& oldFilter = legacy.Entities().front().Light->LocalShadows.Filter;
        Check(oldFilter.Enabled && oldFilter.Radius == 1 && oldFilter.Quality == MyEngine::ShadowFilterQuality::Medium,
            "Legacy v11 did not inherit default PCF");
        for (const char* fields : {"2 1 1 1 1 1", "1 3 1 1 1 1", "1 1 -1 1 1 1", "1 1 1 1 1 9"})
        {
            write(12, fields);
            bool rejected = false;
            try { (void)MyEngine::SceneSerializer::Load(legacyFile); }
            catch (const std::runtime_error&) { rejected = true; }
            Check(rejected, "Malformed PCF scene accepted");
        }
        Check(glGetError() == GL_NO_ERROR, "OpenGL error in adjustable PCF tests");
    }

    void TestPCSS(const MyEngine::SceneRenderer& renderer,
        const std::shared_ptr<const MyEngine::Model>& quad, const std::filesystem::path& scratch)
    {
        for (auto type : {MyEngine::LightType::Directional, MyEngine::LightType::Point, MyEngine::LightType::Spot})
        {
            MyEngine::Scene scene;
            MyEngine::TransformComponent pose;
            pose.Scale = {6,6,1};
            const auto ground = scene.CreateEntity("Receiver", pose, quad);
            pose = {};
            pose.Position.z = 0.05F;
            const auto blocker = scene.CreateEntity("Blocker", pose, quad);
            pose.Position = {2,0,5};
            pose.RotationDegrees.y = 21.8F;
            const auto lamp = scene.CreateEntity("PCSS light", pose);
            MyEngine::LightComponent light;
            light.Type = type;
            light.Intensity = 8;
            light.Range = 20;
            light.OuterAngleDegrees = 45;
            light.Shadows.Enabled = light.LocalShadows.Enabled = true;
            light.Shadows.HalfExtent = 4;
            light.Shadows.Distance = 10;
            light.Shadows.FarClip = 20;
            light.Shadows.MinBias = light.LocalShadows.MinBias = 0.0001F;
            light.Shadows.SlopeBias = light.LocalShadows.SlopeBias = 0.0001F;
            auto& config = type == MyEngine::LightType::Directional ? light.Shadows.Filter : light.LocalShadows.Filter;
            config.Mode = MyEngine::ShadowFilterMode::PCSS;
            config.Quality = MyEngine::ShadowFilterQuality::High;
            config.SourceRadius = 0.7F;
            config.AngularRadiusDegrees = 5;
            config.MaxRadius = 64;
            config.SearchRadius = 128;
            Check(scene.SetLight(lamp, light), "Could not create PCSS fixture");
            auto& filter = type == MyEngine::LightType::Directional ?
                scene.FindLight(lamp)->Shadows.Filter : scene.FindLight(lamp)->LocalShadows.Filter;
            MyEngine::RenderCamera camera;
            camera.Position = {0,0,6};
            camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0,1,0));
            camera.Projection = glm::ortho(-3.0F,3.0F,-3.0F,3.0F,0.1F,20.0F);
            MyEngine::RenderSettings settings;
            settings.AmbientLight = glm::vec3(0.1F);
            MyEngine::Framebuffer target(128,128, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
            const auto render = [&]() {
                const auto result = renderer.Render(MyEngine::RenderSnapshot::Capture(scene, camera, settings, 110), target);
                Check(result.ResolvePickIndex(target.ReadPickIndex(20,64)) == ground, "PCSS broke picking");
                auto pixels = ReadColors<float>(target, GL_FLOAT);
                for (float value : pixels) Check(std::isfinite(value), "PCSS generated non-finite values");
                return pixels;
            };
            const auto setShadows = [&](bool enabled) {
                scene.FindLight(lamp)->Shadows.Enabled = enabled;
                scene.FindLight(lamp)->LocalShadows.Enabled = enabled;
            };
            std::vector<std::size_t> receiverPixels;
            const auto partialPixels = [&](float gap) {
                receiverPixels.clear();
                scene.FindTransform(blocker)->Position.z = gap;
                setShadows(false);
                const auto bright = render();
                setShadows(true);
                const auto soft = render();
                int count = 0;
                for (int y = 0; y < 128; ++y)
                    for (int x = 0; x < 128; ++x)
                    {
                        const auto i = (y * 128 + x) * 4;
                        const float shadow = (bright[i] - soft[i]) / std::max(bright[i] - 0.1F, 0.001F);
                        if (shadow > 0.1F && shadow < 0.9F && target.ReadPickIndex(x,y) == 0)
                        {
                            ++count;
                            receiverPixels.push_back(i);
                        }
                    }
                return count;
            };
            const int nearCount = partialPixels(0.05F);
            const int farCount = partialPixels(2.0F);
            MyEngine::Log::Info("PCSS type ", static_cast<int>(type), " partial pixels near/far: ", nearCount, "/", farCount);
            Check(farCount > nearCount + 20, "PCSS did not widen penumbra with blocker/receiver separation");
            Check(nearCount < farCount / 4, "Contact PCSS retained excessive false self-shadowing");
            const auto soft = render();
            for (auto quality : {MyEngine::ShadowFilterQuality::Low, MyEngine::ShadowFilterQuality::Medium})
            {
                filter.Quality = quality;
                render();
            }
            filter.Quality = MyEngine::ShadowFilterQuality::High;
            filter.Enabled = false;
            const auto hard = render();
            filter.Enabled = true;
            const float size = type == MyEngine::LightType::Directional ? filter.AngularRadiusDegrees : filter.SourceRadius;
            if (type == MyEngine::LightType::Directional) filter.AngularRadiusDegrees = 0;
            else filter.SourceRadius = 0;
            Check(render() == hard, "Zero PCSS source size must match hard shadows");
            if (type == MyEngine::LightType::Directional) filter.AngularRadiusDegrees = size;
            else filter.SourceRadius = size;
            filter.Radius = 0;
            Check(render() == soft, "PCF radius incorrectly controlled PCSS");
            const auto frozen = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 111);
            const auto path = scratch / "pcss.scene";
            MyEngine::SceneSerializer::Save(scene, path);
            const auto loaded = MyEngine::SceneSerializer::Load(path);
            const auto& saved = *loaded.Entities().back().Light;
            const auto& restored = type == MyEngine::LightType::Directional ? saved.Shadows.Filter : saved.LocalShadows.Filter;
            Check(restored.Mode == MyEngine::ShadowFilterMode::PCSS && restored.SourceRadius == 0.7F &&
                restored.AngularRadiusDegrees == 5 && restored.MaxRadius == 64 && restored.SearchRadius == 128,
                "PCSS scene round trip failed");
            filter.Mode = MyEngine::ShadowFilterMode::PCF;
            (void)renderer.Render(frozen, target);
            Check(ReadColors<float>(target, GL_FLOAT) == soft, "PCSS old snapshot changed");
            filter.Mode = MyEngine::ShadowFilterMode::PCSS;
            scene.DestroyEntity(blocker);
            const auto clear = render();
            int recovered = 0;
            for (const auto i : receiverPixels) if (clear[i] > soft[i] + 0.01F) ++recovered;
            Check(recovered > 20, "PCSS retained removed blocker");
        }
        const auto file = scratch / "pcss-legacy.scene";
        const auto write = [&](int version, const char* fields) {
            std::ofstream(file) << "MYENGINE_SCENE " << version << "\n1\n"
                << "entity \"Spot\" 0 0 0 0 0 0 1 1 1 \"\" 0 0 0 0 \"\" \"\" 0 0 0 0 0 "
                << "1 2 1 1 1 1 1 5 0 0 0 0 20 40 .1 100 .0005 .005 15 25 1 .1 .0001 .0005 " << fields << '\n';
        };
        write(12, "1 1 1 1 1 1");
        const auto legacy = MyEngine::SceneSerializer::Load(file);
        Check(legacy.Entities().front().Light->LocalShadows.Filter.Mode == MyEngine::ShadowFilterMode::PCF,
            "Legacy v12 unexpectedly enabled PCSS");
        for (const char* fields : {"1 1 1 2 .1 .25 32 64 1 1 1 0 .1 .25 32 64",
            "1 1 1 1 -.1 .25 32 64 1 1 1 0 .1 .25 32 64",
            "1 1 1 1 .1 .25 0 64 1 1 1 0 .1 .25 32 64"})
        {
            write(13, fields);
            bool rejected = false;
            try { (void)MyEngine::SceneSerializer::Load(file); }
            catch (const std::runtime_error&) { rejected = true; }
            Check(rejected, "Malformed PCSS scene accepted");
        }
        Check(glGetError() == GL_NO_ERROR, "GL error during PCSS tests");
    }

    void TestCSM(const MyEngine::SceneRenderer& renderer, const std::shared_ptr<const MyEngine::Model>& quad,
        const std::filesystem::path& scratch)
    {
        MyEngine::Scene scene;
        MyEngine::TransformComponent pose;
        pose.Scale = {6,6,1};
        const auto ground = scene.CreateEntity("Receiver", pose, quad);
        pose = {};
        pose.Position.z = 8; // 在相机后方，但位于灯光到接收面的路径上。
        const auto caster = scene.CreateEntity("Offscreen caster", pose, quad);
        const auto sun = scene.CreateEntity("CSM sun", {});
        MyEngine::LightComponent light;
        light.Shadows.Enabled = light.Shadows.UseCSM = true;
        light.Shadows.ShadowDistance = 20;
        Check(scene.SetLight(sun, light), "Could not create CSM fixture");
        MyEngine::RenderCamera camera;
        camera.Position = {0,0,5};
        camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0,1,0));
        camera.Projection = glm::ortho(-3.0F,3.0F,-3.0F,3.0F,0.1F,50.0F);
        MyEngine::RenderSettings settings;
        settings.AmbientLight = glm::vec3(0.1F);
        const auto snapshot = MyEngine::RenderSnapshot::Capture(scene,camera,settings,120);
        const auto cascades = MyEngine::BuildDirectionalCascades(snapshot,snapshot.DirectionalLights()[0]);
        Check(cascades.Count == 4 && std::abs(cascades.ShadowFar-20) < 0.001F, "CSM distance/camera extraction failed");
        for (int i = 0; i < 4; ++i)
        {
            Check(cascades.Splits[i] > (i ? cascades.Splits[i-1] : cascades.CameraNear), "CSM splits not increasing");
            const auto& c = cascades.Cascades[i];
            Check(c.Near > 0 && c.Far > c.Near && c.WorldTexel > 0, "Invalid CSM depth bounds");
            // 后续层必须覆盖前一级的混合带，包括该处的视锥四个角。
            const float start = i ? cascades.Splits[i-1] -
                (cascades.Splits[i-1]-(i>1?cascades.Splits[i-2]:cascades.CameraNear))*light.Shadows.CascadeBlendRatio : cascades.CameraNear;
            for (float depth : {start,cascades.Splits[i]})
                for (int corner = 0; corner < 4; ++corner)
                {
                    const glm::vec3 world{(corner&1)?3.0F:-3.0F,(corner&2)?3.0F:-3.0F,5-depth};
                    auto p = c.Matrix * glm::vec4(world,1);
                    p /= p.w;
                    Check(std::abs(p.x) <= 1.001F && std::abs(p.y) <= 1.001F && std::abs(p.z) <= 1.001F,
                        "CSM does not cover receiver frustum or blend overlap");
                }
        }
        int stationary = 0, moved = 0;
        float previous = (cascades.Cascades[0].Matrix * glm::vec4(0,0,0,1)).x;
        for (int i = 1; i <= 20; ++i)
        {
            auto shifted = camera;
            const glm::vec3 delta(i * cascades.Cascades[0].WorldTexel * 0.1F,0,0);
            shifted.Position += delta;
            shifted.View = camera.View * glm::translate(glm::mat4(1),-delta);
            const auto frame = MyEngine::RenderSnapshot::Capture(scene,shifted,settings,121);
            const auto set = MyEngine::BuildDirectionalCascades(frame,frame.DirectionalLights()[0]);
            const float x = (set.Cascades[0].Matrix * glm::vec4(0,0,0,1)).x;
            const float texelDelta = (x-previous)*1024;
            Check(std::abs(texelDelta-std::round(texelDelta)) < 0.002F, "CSM grid did not move in texel increments");
            if (std::abs(texelDelta) < 0.01F) ++stationary; else ++moved;
            previous = x;
        }
        Check(stationary > 10 && moved > 0, "CSM snapping did not stabilize camera movement");
        MyEngine::Framebuffer target(128,128,{.ColorFormat=MyEngine::FramebufferColorFormat::RGBA16F});
        const auto render = [&]() {
            const auto frame = MyEngine::RenderSnapshot::Capture(scene,camera,settings,122);
            const auto result = renderer.Render(frame,target);
            Check(result.ResolvePickIndex(target.ReadPickIndex(64,64)) == ground, "CSM broke picking");
            const auto pixels = ReadColors<float>(target,GL_FLOAT);
            for (float value : pixels) Check(std::isfinite(value), "Non-finite CSM output");
            return glm::vec3(pixels[(64*128+64)*4],pixels[(64*128+64)*4+1],pixels[(64*128+64)*4+2]);
        };
        for (auto mode : {MyEngine::ShadowFilterMode::PCF,MyEngine::ShadowFilterMode::PCSS})
        {
            scene.FindLight(sun)->Shadows.Filter.Mode = mode;
            Check(render().r < 0.15F, "Camera-external caster did not shadow receiver under CSM");
        }
        GLint oldGeneric = 0, oldIndexed = 0, alignment = 0;
        glGetIntegerv(GL_UNIFORM_BUFFER_BINDING,&oldGeneric);
        glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING,3,&oldIndexed);
        glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT,&alignment);
        GLuint externalBuffer = 0;
        glGenBuffers(1,&externalBuffer);
        glBindBuffer(GL_UNIFORM_BUFFER,externalBuffer);
        glBufferData(GL_UNIFORM_BUFFER,alignment+128,nullptr,GL_DYNAMIC_DRAW);
        glBindBufferRange(GL_UNIFORM_BUFFER,3,externalBuffer,alignment,128);
        render();
        GLint generic = 0, indexed = 0;
        GLint64 offset = 0, size = 0;
        glGetIntegerv(GL_UNIFORM_BUFFER_BINDING,&generic);
        glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING,3,&indexed);
        glGetInteger64i_v(GL_UNIFORM_BUFFER_START,3,&offset);
        glGetInteger64i_v(GL_UNIFORM_BUFFER_SIZE,3,&size);
        Check(generic == static_cast<GLint>(externalBuffer) && indexed == generic && offset == alignment && size == 128,
            "CSM failed to restore external UBO binding range");
        glBindBufferBase(GL_UNIFORM_BUFFER,3,oldIndexed);
        glBindBuffer(GL_UNIFORM_BUFFER,oldGeneric);
        glDeleteBuffers(1,&externalBuffer);
        scene.FindLight(sun)->Shadows.Filter.Enabled = false;
        Check(render().r < 0.15F, "CSM hard shadows failed");
        scene.FindTransform(ground)->Position.z = 5-18;
        Check(render().r < 0.15F, "CSM last cascade lost its caster before fade");
        scene.FindTransform(ground)->Position.z = 5-19.9F;
        Check(render().r > 1.05F, "CSM distance fade failed");
        scene.FindTransform(ground)->Position.z = 5-21;
        Check(render().r > 1.05F, "CSM shadow extended beyond distance");
        const auto path = scratch/"csm.scene";
        MyEngine::SceneSerializer::Save(scene,path);
        const auto loaded = MyEngine::SceneSerializer::Load(path);
        Check(loaded.Entities().back().Light->Shadows.UseCSM &&
            loaded.Entities().back().Light->Shadows.ShadowDistance == 20, "CSM round trip failed");
        scene.DestroyEntity(caster);
        scene.FindLight(sun)->Shadows.UseCSM = false;
        settings.DebugCascades = true;
        scene.FindTransform(ground)->Position.z = 0;
        Check(glm::length(render()-glm::vec3(1.1F)) < 0.02F, "CSM toggle retained stale debug or UBO data");
        scene.FindLight(sun)->Shadows.UseCSM = true;
        settings.DebugCascades = true;
        const glm::vec3 colors[] = {{1,.3F,.3F},{.3F,1,.3F},{.3F,.5F,1},{1,.8F,.2F}};
        for (int i = 0; i < 4; ++i)
        {
            const float start = i ? cascades.Splits[i-1] : cascades.CameraNear;
            scene.FindTransform(ground)->Position.z = 5-(start+cascades.Splits[i])*0.5F;
            const auto actual = render();
            const auto expected = glm::mix(glm::vec3(1.1F),colors[i],0.55F);
            Check(glm::length(actual-expected) < 0.02F, "CSM debug colors or depth selection failed");
        }
        // 透视相机和竖直方向光的备用 up 也必须产生有限、单调的四级数据。
        camera.Projection = glm::perspective(glm::radians(45.0F),1.0F,0.2F,100.0F);
        scene.FindTransform(sun)->RotationDegrees.x = -90;
        const auto frame = MyEngine::RenderSnapshot::Capture(scene,camera,settings,123);
        Check(MyEngine::BuildDirectionalCascades(frame,frame.DirectionalLights()[0]).Count == 4,
            "Perspective/vertical-light cascades failed");
        render();
        const auto legacyPath = scratch/"csm-legacy.scene";
        const auto write = [&](int version, const char* fields) {
            std::ofstream(legacyPath) << "MYENGINE_SCENE " << version << "\n1\n"
                << "entity \"Sun\" 0 0 0 0 0 0 1 1 1 \"\" 0 0 0 0 \"\" \"\" 0 0 0 0 0 "
                << "1 0 1 1 1 1 1 5 1 0 0 0 20 40 .1 100 .0005 .005 15 25 0 .1 .0001 .0005 "
                << "1 1 1 0 .1 .25 32 64 1 1 1 0 .1 .25 32 64 " << fields << '\n';
        };
        write(13,"");
        const auto oldScene = MyEngine::SceneSerializer::Load(legacyPath);
        Check(!oldScene.Entities().front().Light->Shadows.UseCSM, "Legacy scene enabled CSM unexpectedly");
        for (const char* fields : {"2 80 .65 .1 .1 5 .5 1 .5", "1 -1 .65 .1 .1 5 .5 1 .5",
            "1 80 2 .1 .1 5 .5 1 .5", "1 80 .65 .9 .1 5 .5 1 .5"})
        {
            write(14,fields);
            bool rejected = false;
            try { (void)MyEngine::SceneSerializer::Load(legacyPath); }
            catch (const std::runtime_error&) { rejected = true; }
            Check(rejected,"Malformed CSM scene accepted");
        }
        Check(glGetError() == GL_NO_ERROR,"OpenGL error during CSM tests");
    }

    void TestPBR(const MyEngine::SceneRenderer& renderer,
        const std::shared_ptr<const MyEngine::Model>& model, const std::filesystem::path& scratch)
    {
        MyEngine::Scene scene;
        const auto id = scene.CreateEntity("PBR", {}, model);
        auto& material = scene.FindModel(id)->Overrides;
        material.Shading = MyEngine::ShadingModel::PBR;
        material.Metallic = 0.0F;
        material.Roughness = 0.2F;
        material.DiffuseTint = glm::vec3(0.5F);
        MyEngine::RenderCamera camera;
        camera.Position = {0.0F, 0.0F, 3.0F};
        camera.View = glm::lookAt(camera.Position, glm::vec3(0.0F), glm::vec3(0.0F, 1.0F, 0.0F));
        camera.Projection = glm::ortho(-2.0F, 2.0F, -2.0F, 2.0F, 0.1F, 10.0F);
        MyEngine::RenderSettings settings;
        settings.AmbientLight = glm::vec3(0.0F);
        settings.DefaultLight.Direction = {0.0F, 0.0F, -1.0F};
        settings.DefaultLight.Diffuse = glm::vec3(1.0F);
        MyEngine::Framebuffer hdr(128, 128, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
        constexpr auto center = (64 * 128 + 64) * 4;
        const auto render = [&]() {
            const auto frame = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 40);
            const auto result = renderer.Render(frame, hdr);
            Check(result.ResolvePickIndex(hdr.ReadPickIndex(64, 64)) == id, "PBR broke picking");
            auto pixels = ReadColors<float>(hdr, GL_FLOAT);
            for (float value : pixels)
                Check(std::isfinite(value), "PBR generated a non-finite HDR value");
            return glm::vec3(pixels[center], pixels[center + 1], pixels[center + 2]);
        };
        const auto smooth = render();
        material.Roughness = 0.8F;
        const auto rough = render();
        Check(smooth.r > rough.r * 2.0F && smooth.r > 1.0F,
            "PBR roughness did not broaden the highlight or preserve HDR");

        material.Metallic = 1.0F;
        material.Roughness = 0.4F;
        material.DiffuseTint = glm::vec3(0.8F, 0.2F, 0.05F);
        const auto metal = render();
        Check(metal.r > metal.g * 3.0F && metal.g > metal.b * 3.0F,
            "Metal reflection did not use the base color");
        material.SpecularMap = std::make_shared<MyEngine::Texture2D>(scratch / "specular.ppm");
        Check(glm::length(render() - metal) < 0.001F, "PBR incorrectly used the Phong specular map");

        const auto frozen = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 41);
        const auto file = scratch / "pbr.scene";
        MyEngine::SceneSerializer::Save(scene, file);
        const auto loaded = MyEngine::SceneSerializer::Load(file);
        const auto& restored = loaded.Entities().front().RenderModel.Overrides;
        Check(restored.Shading == material.Shading && restored.Metallic == material.Metallic &&
            restored.Roughness == material.Roughness, "PBR overrides did not survive scene round trip");
        const auto clone = scene.CreateEntity("Same model", {}, model);
        Check(!scene.FindModel(clone)->Overrides.Shading && model->Materials().front().Shading ==
            MyEngine::ShadingModel::Phong, "Entity overrides changed the shared model");
        scene.DestroyEntity(clone);
        // CreateEntity 可能使实体 vector 重分配，此后重新获取覆盖对象。
        auto& changed = scene.FindModel(id)->Overrides;
        changed.Metallic = 0.0F;
        changed.Roughness = 1.0F;
        (void)renderer.Render(frozen, hdr);
        const auto frozenPixels = ReadColors<float>(hdr, GL_FLOAT);
        Check(std::abs(frozenPixels[center] - metal.r) < 0.001F,
            "Editing PBR parameters changed an existing snapshot");
        changed.Roughness = 0.0F;
        render(); // 最低粗糙度也必须产生有限值。

        changed.Metallic = 1.0F;
        changed.Roughness = 0.4F;
        settings.DefaultLight.Diffuse = glm::vec3(0.0F);
        settings.AmbientLight = glm::vec3(1.0F);
        // 没有 IBL 时，纯金属不能从临时环境漫反射项获得亮度。
        Check(glm::length(render()) < 0.001F, "Metal incorrectly received ambient diffuse light");
        settings.AmbientLight = glm::vec3(0.0F);
        MyEngine::TransformComponent lightPose;
        lightPose.Position = {0.0F, 0.0F, 1.0F};
        const auto lamp = scene.CreateEntity("PBR point", lightPose);
        Check(scene.SetLight(lamp, MyEngine::LightComponent{.Type = MyEngine::LightType::Point,
            .Color = {1.0F, 1.0F, 1.0F}, .Intensity = 4.0F, .Range = 4.0F}),
            "Could not create PBR point light");
        Check(render().r > 0.01F, "Point light did not contribute to PBR");
        scene.FindTransform(lamp)->Position.z = 10.0F;
        Check(glm::length(render()) < 0.001F, "Out-of-range point light contributed to PBR");

        MyEngine::MaterialOverrides invalid;
        invalid.Metallic = 1.1F;
        Check(!invalid.IsValid(), "Out-of-range metallic accepted");
        invalid = {};
        invalid.Roughness = std::numeric_limits<float>::quiet_NaN();
        Check(!invalid.IsValid(), "NaN roughness accepted");
        invalid = {};
        invalid.Shading = static_cast<MyEngine::ShadingModel>(9);
        Check(!invalid.IsValid(), "Unknown shading model accepted");

        const auto legacy = scratch / "pbr-legacy.scene";
        std::ofstream(legacy) << "MYENGINE_SCENE 8\n1\nentity \"Legacy\" 0 0 0 0 0 0 1 1 1 "
            << std::quoted(model->SourcePath().generic_string()) << " 0 0 0 0 \"\" \"\" 0 0 0\n";
        const auto oldScene = MyEngine::SceneSerializer::Load(legacy);
        const auto& oldMaterial = oldScene.Entities().front().RenderModel.Overrides;
        Check(!oldMaterial.Shading && !oldMaterial.Metallic && !oldMaterial.Roughness,
            "v8 scene did not preserve default Phong materials");
        for (const char* fields : {"1 8 0 0", "1 1 1 -0.1 0", "0 0 1 1.1", "2 0 0"})
        {
            std::ofstream(legacy) << "MYENGINE_SCENE 9\n1\nentity \"Invalid\" 0 0 0 0 0 0 1 1 1 "
                << std::quoted(model->SourcePath().generic_string()) << " 0 0 0 0 \"\" \"\" 0 0 " << fields << " 0\n";
            bool rejected = false;
            try { (void)MyEngine::SceneSerializer::Load(legacy); }
            catch (const std::runtime_error&) { rejected = true; }
            Check(rejected, "Malformed PBR scene was accepted");
        }
        Check(glGetError() == GL_NO_ERROR, "OpenGL error during PBR tests");
    }

    void TestNormalMapping(const MyEngine::SceneRenderer& renderer,
        const std::shared_ptr<const MyEngine::Model>& quad, const std::filesystem::path& scratch)
    {
        const auto flatPath = scratch / "normal-flat.ppm";
        const auto tiltedPath = scratch / "normal-up.ppm";
        WritePixelTexture(flatPath, {static_cast<char>(128), static_cast<char>(128), static_cast<char>(255)});
        WritePixelTexture(tiltedPath, {static_cast<char>(128), static_cast<char>(218), static_cast<char>(218)});

        MyEngine::Scene scene;
        const auto id = scene.CreateEntity("Normal test", {}, quad);
        auto& material = scene.FindModel(id)->Overrides;
        material.Shading = MyEngine::ShadingModel::PBR;
        MyEngine::RenderCamera camera;
        camera.Position = {0, 0, 3};
        camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0, 1, 0));
        camera.Projection = glm::ortho(-1.0F, 1.0F, -1.0F, 1.0F, 0.1F, 10.0F);
        MyEngine::RenderSettings settings;
        settings.AmbientLight = glm::vec3(0);
        settings.DefaultLight.Direction = glm::normalize(glm::vec3(0, -1, -0.35F));
        settings.DefaultLight.Diffuse = glm::vec3(1);
        MyEngine::Framebuffer hdr(64, 64, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});

        const auto render = [&]() {
            (void)renderer.Render(MyEngine::RenderSnapshot::Capture(scene, camera, settings, 51), hdr);
            return ReadColors<float>(hdr, GL_FLOAT)[(32 * 64 + 32) * 4];
        };
        const float baseline = render();
        material.NormalMap = std::make_shared<MyEngine::Texture2D>(flatPath);
        Check(std::abs(render() - baseline) < 0.005F, "Flat normal map should preserve shading");
        material.NormalMap = std::make_shared<MyEngine::Texture2D>(tiltedPath);
        const float tilted = render();
        Check(tilted > baseline + 0.08F, "Normal map +Y must tilt toward the light above the quad");

        const auto scenePath = scratch / "normal.scene";
        MyEngine::SceneSerializer::Save(scene, scenePath);
        scene = MyEngine::SceneSerializer::Load(scenePath);
        const auto& restored = scene.Entities().front().RenderModel.Overrides;
        Check(restored.NormalMap && restored.NormalMap->SourcePath() == tiltedPath &&
            std::abs(render() - tilted) < 0.002F, "Normal map override did not survive scene reload");
        Check(glGetError() == GL_NO_ERROR, "OpenGL error during normal mapping tests");
    }

    void TestEnvironmentLighting(const MyEngine::SceneRenderer& renderer,
        const std::shared_ptr<const MyEngine::Model>& quad, const std::filesystem::path& scratch,
        const std::filesystem::path& assets)
    {
        const auto panorama = scratch / "constant.hdr";
        {
            std::ofstream file(panorama, std::ios::binary);
            file << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 1\n";
            const unsigned char rgbe[]{128, 64, 32, 130}; // 线性 RGB = (2, 1, 0.5)。
            file.write(reinterpret_cast<const char*>(rgbe), sizeof(rgbe));
        }

        MyEngine::Scene scene;
        const auto id = scene.CreateEntity("IBL quad", {}, quad);
        auto& material = scene.FindModel(id)->Overrides;
        material.Shading = MyEngine::ShadingModel::PBR;
        material.DiffuseTint = glm::vec3(1.0F);
        material.Roughness = 0.25F;
        material.Metallic = 0.0F;
        auto& environment = scene.Environment();
        environment.SourcePath = panorama;
        glViewport(3, 4, 200, 150);
        glActiveTexture(GL_TEXTURE3);
        glEnable(GL_SCISSOR_TEST);
        environment.Asset = renderer.LoadEnvironment(panorama);
        GLint viewport[4]{};
        GLint activeTexture = 0;
        glGetIntegerv(GL_VIEWPORT, viewport);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
        Check(viewport[0] == 3 && viewport[1] == 4 && viewport[2] == 200 && viewport[3] == 150 &&
            activeTexture == GL_TEXTURE3 && glIsEnabled(GL_SCISSOR_TEST), "IBL bake leaked OpenGL state");
        glDisable(GL_SCISSOR_TEST);
        environment.Enabled = true;

        MyEngine::RenderSettings settings;
        settings.AmbientLight = glm::vec3(0);
        settings.DefaultLight.Diffuse = glm::vec3(0);
        MyEngine::RenderCamera camera;
        camera.Position = {0, 0, 3};
        camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0, 1, 0));
        camera.Projection = glm::perspective(glm::radians(50.0F), 1.0F, 0.1F, 10.0F);
        MyEngine::Framebuffer hdr(65, 65, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});

        const auto capture = [&]() { return MyEngine::RenderSnapshot::Capture(scene, camera, settings, 50); };
        const auto render = [&](const MyEngine::RenderSnapshot& snapshot, int x, int y) {
            const auto result = renderer.Render(snapshot, hdr);
            Check(result.ResolvePickIndex(hdr.ReadPickIndex(32, 32)) == id && hdr.ReadPickIndex(0, 0) == -1,
                "Skybox changed model or background picking IDs");
            const auto pixels = ReadColors<float>(hdr, GL_FLOAT);
            const auto offset = (y * 65 + x) * 4;
            return glm::vec3(pixels[offset], pixels[offset + 1], pixels[offset + 2]);
        };

        const glm::vec3 expected(2.0F, 1.0F, 0.5F);
        const auto sky = render(capture(), 0, 0);
        const auto dielectric = render(capture(), 32, 32);
        Check(glm::length(sky - expected) < 0.005F && glm::length(dielectric - expected) < 0.04F,
            "Constant HDR lost its range or diffuse irradiance normalization");
        material.Metallic = 1.0F;
        Check(glm::length(render(capture(), 32, 32) - expected) < 0.04F,
            "Metal did not receive specular IBL");

        const auto frozen = capture();
        environment.Intensity = 0.25F;
        environment.ShowSkybox = false;
        environment.RotationDegrees = 67.0F;
        const auto dimmed = render(capture(), 32, 32);
        Check(glm::length(dimmed - expected * 0.25F) < 0.015F &&
            glm::length(render(frozen, 0, 0) - sky) < 0.005F,
            "IBL intensity or frozen environment settings are incorrect");
        const auto scenePath = scratch / "ibl.scene";
        MyEngine::SceneSerializer::Save(scene, scenePath);
        const auto loaded = MyEngine::SceneSerializer::Load(scenePath);
        Check(loaded.Environment().SourcePath == panorama && loaded.Environment().Enabled &&
            !loaded.Environment().ShowSkybox && loaded.Environment().Intensity == 0.25F &&
            loaded.Environment().RotationDegrees == 67.0F, "IBL settings did not survive scene reload");

        environment.SourcePath = assets / "environments/studio.hdr";
        environment.Asset = renderer.LoadEnvironment(environment.SourcePath);
        environment.Intensity = 1.0F;
        environment.RotationDegrees = 0.0F;
        camera.Position = {0.085F, -2.23F, 3.0F};
        camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0, 1, 0));
        material.Roughness = 0.05F;
        const auto smooth = render(capture(), 32, 32);
        material.NormalMap = std::make_shared<MyEngine::Texture2D>(scratch / "normal-up.ppm");
        Check(render(capture(), 32, 32).r < smooth.r * 0.5F,
            "Normal mapping did not redirect the IBL reflection away from the brightest light");
        material.NormalMap.reset();
        material.Roughness = 0.85F;
        const auto rough = render(capture(), 32, 32);
        Check(smooth.r > 2.0F && smooth.r > rough.r * 2.0F,
            "GGX mip levels did not broaden the studio reflection");
        environment.RotationDegrees = 180.0F;
        material.Roughness = 0.05F;
        Check(render(capture(), 32, 32).r < smooth.r * 0.5F, "Environment yaw did not rotate the reflection");
        Check(glGetError() == GL_NO_ERROR, "OpenGL error during IBL tests");
    }

    void TestReflectionProbes(const MyEngine::SceneRenderer& renderer,
        const std::shared_ptr<const MyEngine::Model>& quad, const std::filesystem::path& scratch)
    {
        using namespace MyEngine;
        Scene scene;
        const auto metal = scene.CreateEntity("Metal receiver", {}, quad);
        auto& material = scene.FindModel(metal)->Overrides;
        material.Shading = ShadingModel::PBR;
        material.Metallic = 1.0F;
        material.Roughness = 0.05F;
        const auto light = scene.CreateEntity("Disabled light", {});
        scene.SetLight(light, LightComponent{.Enabled = false});

        const auto addProbe = [&](float x, const glm::vec3& color) {
            const auto backdrop = scene.CreateEntity("Colored backdrop",
                {.Position = {x, 0.0F, 5.0F}, .Scale = {2.5F, 2.5F, 1.0F}}, quad);
            scene.FindModel(backdrop)->Overrides.DiffuseTint = color;
            const auto id = scene.CreateEntity("Reflection Probe", {.Position = {x, 0.0F, 0.0F}});
            Check(scene.SetReflectionProbe(id, ReflectionProbeComponent{.CaptureFar = 20.0F,
                .InnerRadius = 1.0F, .OuterRadius = 3.0F}), "Could not add reflection probe");
            return id;
        };
        const auto red = addProbe(-2.0F, {1.0F, 0.0F, 0.0F});
        const auto blue = addProbe(2.0F, {0.0F, 0.0F, 1.0F});

        const auto bake = [&](EntityID id) {
            auto& probe = *scene.FindReflectionProbe(id);
            const auto position = scene.FindTransform(id)->Position;
            probe.BakedAsset = renderer.BakeReflectionProbe(scene, position, probe.CaptureFar, metal);
            probe.BakedPosition = position;
            probe.BakedFar = probe.CaptureFar;
        };
        bake(red);
        bake(blue);

        const glm::vec3 eye(0.0F, 0.0F, 3.0F);
        const RenderCamera camera{glm::lookAt(eye, glm::vec3(0), glm::vec3(0, 1, 0)),
            glm::perspective(glm::radians(50.0F), 1.0F, 0.1F, 30.0F), eye};
        Framebuffer hdr(65, 65, {.ColorFormat = FramebufferColorFormat::RGBA16F});
        RenderSettings settings;
        settings.InspectReflectionWeights = metal;
        const auto sample = [&] {
            const auto result = renderer.Render(RenderSnapshot::Capture(scene, camera, settings, 63), hdr);
            Check(result.ResolvePickIndex(hdr.ReadPickIndex(32, 32)) == metal, "Probe render changed picking");
            const auto pixels = ReadColors<float>(hdr, GL_FLOAT);
            const auto offset = (32 * 65 + 32) * 4;
            return std::pair{glm::vec3(pixels[offset], pixels[offset + 1], pixels[offset + 2]),
                result.ReflectionWeights};
        };
        const auto [mixed, weights] = sample();
        Check(weights.Probes == std::array{red, blue} && weights.Local == std::array{0.5F, 0.5F} &&
            weights.Sky == 0.0F && mixed.r > 0.12F && mixed.b > 0.12F && mixed.g < 0.02F,
            "Two captured Cubemaps did not blend red and blue");
        scene.FindReflectionProbe(blue)->Enabled = false;
        const auto [redOnly, edgeWeights] = sample();
        Check(edgeWeights.Local[0] == 0.5F && edgeWeights.Sky == 0.5F &&
            std::abs(redOnly.r - mixed.r) < 0.004F && redOnly.b < 0.02F,
            "Probe overlap did not fall back to the global environment weight");
        scene.FindModel(metal)->Overrides.Roughness = 1.0F;
        Check(glm::length(sample().first - redOnly) > 0.04F, "Probe prefilter mip selection did not respond to roughness");
        scene.FindTransform(red)->Position.x -= 0.1F;
        Check(sample().second.Sky == 1.0F, "Moved probe used an out-of-date bake");

        const auto path = scratch / "probes.scene";
        SceneSerializer::Save(scene, path);
        auto reloaded = SceneSerializer::Load(path);
        const auto* restored = reloaded.FindReflectionProbe(red);
        Check(restored && restored->Enabled && restored->CaptureFar == 20.0F &&
            restored->InnerRadius == 1.0F && restored->OuterRadius == 3.0F &&
            !restored->BakedAsset && reloaded.FindReflectionProbe(blue) &&
            !reloaded.FindReflectionProbe(blue)->Enabled, "Probe scene settings did not round-trip");
        Check(glGetError() == GL_NO_ERROR, "OpenGL error during probe capture or sampling");
        Log::Info("Reflection probes passed: HDR capture, dual blending, roughness, invalidation and scene round-trip.");
    }

    void TestAtmosphere(const MyEngine::SceneRenderer& renderer,
        const std::shared_ptr<const MyEngine::Model>& quad, const std::filesystem::path& scratch)
    {
        using namespace MyEngine;
        Scene scene;
        const auto object = scene.CreateEntity("Fog receiver", {}, quad);
        const auto sun = scene.CreateEntity("Sun", {.RotationDegrees = {-45.0F, 0.0F, 0.0F}});
        Check(scene.SetLight(sun, LightComponent{}), "Could not create a sun for atmosphere tests");
        scene.FindModel(object)->Overrides.Shading = ShadingModel::PBR;
        scene.FindModel(object)->Overrides.Metallic = 1.0F;
        auto& environment = scene.Environment();
        environment.UseProceduralSky = true;

        RenderCamera camera;
        camera.Position = {0.0F, 0.0F, 3.0F};
        camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0, 1, 0));
        camera.Projection = glm::perspective(glm::radians(50.0F), 1.0F, 0.1F, 30.0F);
        Framebuffer hdr(65, 65, {.ColorFormat = FramebufferColorFormat::RGBA16F});
        RenderSettings settings;
        const auto capture = [&] { return RenderSnapshot::Capture(scene, camera, settings, 62); };
        const auto render = [&](const RenderSnapshot& snapshot) {
            const auto result = renderer.Render(snapshot, hdr);
            Check(result.ResolvePickIndex(hdr.ReadPickIndex(32, 32)) == object && hdr.ReadPickIndex(0, 58) == -1,
                "Atmosphere changed model or sky picking");
            const auto pixels = ReadColors<float>(hdr, GL_FLOAT);
            const auto read = [&](int x, int y) {
                const auto offset = (y * 65 + x) * 4;
                return glm::vec3(pixels[offset], pixels[offset + 1], pixels[offset + 2]);
            };
            return std::array{read(32, 32), read(0, 58)};
        };

        const auto dayFrame = capture();
        Check(glm::length(dayFrame.Sky().Direction + dayFrame.DirectionalLights().front().Direction) < 0.001F,
            "Sun direction disagrees with the directional light");
        const auto day = render(dayFrame);
        scene.FindTransform(sun)->RotationDegrees.x = 35.0F;
        const auto nightFrame = capture();
        Check(nightFrame.DirectionalLights().front().Diffuse == glm::vec3(0.0F) &&
            dayFrame.DirectionalLights().front().Diffuse.r > 0.5F, "Sunlight did not follow sunset in the snapshot");
        const auto night = render(nightFrame);
        Check(day[1].b > night[1].b * 5.0F && day[0].b > night[0].b * 3.0F,
            "Procedural sky update did not affect both the sky and a metallic material");

        scene.FindTransform(sun)->RotationDegrees.x = -45.0F;
        environment.Fog = {.Enabled = true, .MatchProceduralSky = false, .Color = {0.95F, 0.05F, 0.21F},
            .Density = 0.5F, .StartDistance = 1.0F, .BaseHeight = 0.0F, .HeightFalloff = 0.0F};
        const auto distanceFog = render(capture());
        const auto expected = glm::mix(environment.Fog.Color, day[0], std::exp(-1.0F));
        Check(glm::length(distanceFog[0] - expected) < 0.004F &&
            glm::length(distanceFog[1] - environment.Fog.Color) < 0.004F,
            "Distance fog did not attenuate linear HDR color on both the model and the sky");

        environment.Fog.BaseHeight = -10.0F;
        environment.Fog.HeightFalloff = 0.5F;
        const auto high = render(capture());
        Check(glm::length(high[0] - day[0]) < glm::length(distanceFog[0] - day[0]) * 0.05F,
            "Fog density did not decrease with height");
        environment.Fog.StartDistance = 4.0F;
        Check(glm::length(render(capture())[0] - day[0]) < 0.004F, "Fog affected an object inside Start Distance");

        const auto path = scratch / "atmosphere.scene";
        SceneSerializer::Save(scene, path);
        const auto loaded = SceneSerializer::Load(path);
        const auto& fog = loaded.Environment().Fog;
        Check(loaded.Environment().UseProceduralSky && fog.Enabled && !fog.MatchProceduralSky &&
            fog.Color == environment.Fog.Color && fog.Density == 0.5F && fog.StartDistance == 4.0F &&
            fog.BaseHeight == -10.0F && fog.HeightFalloff == 0.5F, "Atmosphere settings did not survive scene reload");
        std::ofstream(path) << "MYENGINE_SCENE 21\n0\nEnvironment \"\" 0 1 0 1\n";
        const auto legacy = SceneSerializer::Load(path);
        Check(!legacy.Environment().UseProceduralSky && !legacy.Environment().Fog.Enabled,
            "A v21 scene did not preserve its previous appearance");
        Check(glGetError() == GL_NO_ERROR, "OpenGL error during atmosphere tests");
    }

    void TestMSAA(const MyEngine::SceneRenderer& renderer)
    {
        const auto triangle = MyEngine::Model::FromMesh({
            {{-0.85F, -0.8F, 0.0F}}, {{0.8F, -0.8F, 0.0F}}, {{-0.78F, 0.9F, 0.0F}}
        }, {0, 1, 2}, {});
        MyEngine::Scene scene;
        const auto rear = scene.CreateEntity("Slanted triangle", {}, triangle);
        MyEngine::TransformComponent pose;
        pose.Position = {-0.25F, -0.25F, 0.5F};
        pose.Scale = glm::vec3(0.4F);
        const auto front = scene.CreateEntity("Closer triangle", pose, triangle);
        scene.FindModel(front)->Overrides.DiffuseTint = glm::vec3(0.5F, 1.0F, 1.0F);

        MyEngine::RenderCamera camera;
        camera.Position = {0, 0, 3};
        camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0, 1, 0));
        camera.Projection = glm::ortho(-1.0F, 1.0F, -1.0F, 1.0F, 0.1F, 10.0F);
        MyEngine::RenderSettings settings;
        settings.ClearColor = {0.125F, 0.25F, 0.5F, 1.0F};
        settings.AmbientLight = {4, 2, 1};
        settings.DefaultLight.Diffuse = glm::vec3(0);
        settings.DefaultLight.Specular = glm::vec3(0);
        constexpr int width = 64, height = 48;
        MyEngine::Framebuffer hdr(width, height, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
        const auto render = [&] {
            return renderer.Render(MyEngine::RenderSnapshot::Capture(scene, camera, settings, 53), hdr);
        };
        const auto withoutAA = render();
        const auto original = ReadColors<float>(hdr, GL_FLOAT);
        std::vector<int> picks(width * height);
        for (int i = 0; i < width * height; ++i)
            picks[i] = hdr.ReadPickIndex(i % width, i / width);
        Check(withoutAA.SceneSamples == 1 && withoutAA.PickEntities == std::vector{rear, front} &&
            std::find(picks.begin(), picks.end(), 1) != picks.end(), "Invalid MSAA reference scene");

        settings.MSAASamples = 4;
        const bool hadMultisampling = glIsEnabled(GL_MULTISAMPLE) != GL_FALSE;
        glDisable(GL_MULTISAMPLE);
        glViewport(3, 4, 200, 150);
        const auto withAA = render();
        GLint viewport[4]{};
        glGetIntegerv(GL_VIEWPORT, viewport);
        Check(viewport[0] == 3 && viewport[1] == 4 && viewport[2] == 200 && viewport[3] == 150 &&
            !glIsEnabled(GL_MULTISAMPLE), "MSAA did not restore viewport or multisample state");
        if (hadMultisampling) glEnable(GL_MULTISAMPLE);

        const auto resolved = ReadColors<float>(hdr, GL_FLOAT);
        if (withAA.SceneSamples == 1)
        {
            Check(resolved == original, "Unsupported MSAA did not fall back to the usual color path");
            MyEngine::Log::Info("4x MSAA unavailable; verified single-sample fallback.");
        }
        else
        {
            int mixedPixels = 0;
            bool retainedHDR = false;
            for (int i = 0; i < width * height; ++i)
            {
                const float red = resolved[i * 4];
                if (red > 0.175F && red < 3.95F && std::abs(red - 2.0F) > 0.05F)
                    ++mixedPixels;
                retainedHDR |= red > 3.99F;
            }
            Check(withAA.SceneSamples == 4 && mixedPixels > 10 && retainedHDR,
                "4x resolve failed to smooth geometry or retain HDR values");
            MyEngine::Log::Info("MSAA passed: ", mixedPixels, " mixed edge pixels and HDR values retained.");
        }
        for (int i = 0; i < width * height; ++i)
            Check(hdr.ReadPickIndex(i % width, i / width) == picks[i],
                "MSAA changed the single-sample picking rule");

        settings.EnablePicking = false;
        settings.SSAO.Enabled = true;
        const auto runtime = render();
        const int frontPixel = static_cast<int>(std::find(picks.begin(), picks.end(), 1) - picks.begin());
        Check(runtime.SceneSamples == withAA.SceneSamples && runtime.AmbientOcclusionTexture != 0 &&
            runtime.PickEntities.empty() && hdr.ReadPickIndex(frontPixel % width, frontPixel / width) == -1,
            "MSAA or SSAO left stale runtime picking data");
        Check(glGetError() == GL_NO_ERROR, "OpenGL error during MSAA tests");
    }

    void TestSSAO(const MyEngine::SceneRenderer& renderer, const std::filesystem::path& assets)
    {
        MyEngine::Scene scene;
        const glm::vec3 up(0, 1, 0);
        const auto plane = MyEngine::Model::FromMesh({
            {{-4, 0, -4}, up}, {{-4, 0, 4}, up}, {{4, 0, 4}, up}, {{4, 0, -4}, up}
        }, {0, 1, 2, 0, 2, 3}, {.Shading = MyEngine::ShadingModel::PBR});
        const auto ground = scene.CreateEntity("SSAO receiver", {}, plane);
        MyEngine::TransformComponent pose;
        pose.Position.y = 0.4F;
        pose.Scale = glm::vec3(0.8F);
        const auto blocker = scene.CreateEntity("SSAO blocker", pose,
            std::make_shared<MyEngine::Model>(assets / "models/cube/cube.obj"));
        MyEngine::RenderCamera camera;
        camera.Position = {1.8F, 2.8F, 5.5F};
        camera.View = glm::lookAt(camera.Position, glm::vec3(0, 0.1F, 0), up);
        constexpr int width = 160, height = 112;
        camera.Projection = glm::perspective(glm::radians(45.0F), float(width) / height, 0.1F, 50.0F);
        MyEngine::Framebuffer hdr(width, height, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
        MyEngine::RenderSettings settings;
        settings.DefaultLight.Diffuse = glm::vec3(0);
        settings.DefaultLight.Specular = glm::vec3(0);
        const auto render = [&] {
            return renderer.Render(MyEngine::RenderSnapshot::Capture(scene, camera, settings, 52), hdr);
        };

        Check(render().AmbientOcclusionTexture == 0, "Disabled SSAO returned a stale buffer");
        const auto original = ReadColors<float>(hdr, GL_FLOAT);
        settings.SSAO.Enabled = true;
        glViewport(3, 4, 200, 150);
        const auto withAO = render();
        Check(withAO.AmbientOcclusionTexture != 0 && withAO.PickEntities == std::vector{ground, blocker},
            "SSAO preview or picking map was not available");
        GLint viewport[4]{};
        glGetIntegerv(GL_VIEWPORT, viewport);
        Check(viewport[0] == 3 && viewport[1] == 4 && viewport[2] == 200 && viewport[3] == 150 &&
            glIsEnabled(GL_DEPTH_TEST), "SSAO did not restore viewport or depth-test state");

        const auto occluded = ReadColors<float>(hdr, GL_FLOAT);
        std::vector<unsigned char> debug(width * height * 4);
        GLint bound = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
        glBindTexture(GL_TEXTURE_2D, withAO.AmbientOcclusionTexture);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, debug.data());
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(bound));
        const int sky = (height - 1) * width * 4;
        Check(hdr.ReadPickIndex(0, height - 1) == -1 && debug[sky] == 255,
            "SSAO darkened the sky or changed its picking ID");

        std::vector<int> contacts;
        for (int i = 0; i < width * height; ++i)
        {
            const int offset = i * 4;
            if (original[offset] - occluded[offset] > 0.012F &&
                withAO.ResolvePickIndex(hdr.ReadPickIndex(i % width, i / width)) == ground)
            {
                Check(debug[offset] < 250, "Ambient darkening did not match the AO texture");
                contacts.push_back(offset);
            }
        }
        Check(contacts.size() > 20, "SSAO did not darken the ground near a touching object");

        scene.FindTransform(blocker)->Position.y += 2.0F;
        (void)render();
        const auto lifted = ReadColors<float>(hdr, GL_FLOAT);
        std::size_t recovered = 0;
        for (const auto pixel : contacts)
            if (std::abs(lifted[pixel] - original[pixel]) < 0.003F) ++recovered;
        Check(recovered > contacts.size() * 3 / 4, "SSAO darkening remained after lifting the blocker");

        scene.FindTransform(blocker)->Position = pose.Position;
        settings.AmbientLight = glm::vec3(0);
        settings.DefaultLight.Diffuse = glm::vec3(1);
        (void)render();
        const auto directWithAO = ReadColors<float>(hdr, GL_FLOAT);
        settings.SSAO.Enabled = false;
        Check(render().AmbientOcclusionTexture == 0 && ReadColors<float>(hdr, GL_FLOAT) == directWithAO,
            "SSAO should not change direct light or expose a stale preview");
        Check(glGetError() == GL_NO_ERROR, "OpenGL error during SSAO tests");
        MyEngine::Log::Info("SSAO passed: ", contacts.size(), " ground pixels darkened, ", recovered,
            " recovered after lifting the blocker; direct light and picking unchanged.");
    }

    void TestBloom(const std::filesystem::path& shaders)
    {
        MyEngine::BloomPass bloom(shaders);
        const MyEngine::ToneMapPass toneMap(shaders / "tonemap.vert", shaders / "tonemap.frag");
        MyEngine::Framebuffer hdr(65, 49, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
        MyEngine::Framebuffer display(65, 49, {.EnablePicking = false, .EnableDepth = false});
        constexpr int centerX = 32, centerY = 24;
        constexpr int core = (centerY * 65 + centerX) * 4;
        constexpr int nearby = (centerY * 65 + centerX + 4) * 4;
        const bool hadScissor = glIsEnabled(GL_SCISSOR_TEST) != GL_FALSE;
        GLint savedBox[4]{};
        glGetIntegerv(GL_SCISSOR_BOX, savedBox);
        glDisable(GL_SCISSOR_TEST);
        hdr.Begin({0.0625F, 0.0625F, 0.0625F, 1.0F});
        glEnable(GL_SCISSOR_TEST);
        glScissor(centerX, centerY, 1, 1);
        const float bright[]{8.0F, 3.0F, 1.0F, 1.0F};
        const GLint pick[]{7, -1, -1, -1};
        glClearBufferfv(GL_COLOR, 0, bright);
        glClearBufferiv(GL_COLOR, 1, pick);
        hdr.End();
        glScissor(savedBox[0], savedBox[1], savedBox[2], savedBox[3]);
        if (!hadScissor) glDisable(GL_SCISSOR_TEST);

        MyEngine::BloomSettings settings;
        Check(!bloom.Render(hdr, settings), "Disabled Bloom should skip filtering");
        toneMap.Render(hdr, display, 0.0F);
        const auto original = ReadColors<float>(hdr, GL_FLOAT);
        const auto baseline = ReadColors<unsigned char>(display, GL_UNSIGNED_BYTE);

        settings.Enabled = true;
        settings.Intensity = 1.0F;
        settings.SoftKnee = 0.0F;
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, 1, 1);
        glViewport(3, 4, 120, 90);
        glActiveTexture(GL_TEXTURE3);
        const auto* glow = bloom.Render(hdr, settings);
        Check(glow && glow->Width() == 33 && glow->Height() == 25, "Bloom lost odd-sized source pixels");
        toneMap.Render(hdr, display, 0.0F, glow, settings.Intensity);
        GLint viewport[4]{};
        GLint activeTexture = 0;
        glGetIntegerv(GL_VIEWPORT, viewport);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
        Check(viewport[0] == 3 && viewport[1] == 4 && viewport[2] == 120 && viewport[3] == 90 &&
            activeTexture == GL_TEXTURE3 && glIsEnabled(GL_SCISSOR_TEST), "Postprocessing leaked OpenGL state");
        glScissor(savedBox[0], savedBox[1], savedBox[2], savedBox[3]);
        if (!hadScissor) glDisable(GL_SCISSOR_TEST);

        const auto bloomed = ReadColors<unsigned char>(display, GL_UNSIGNED_BYTE);
        Check(bloomed[nearby] > baseline[nearby] &&
            bloomed[nearby] > bloomed[nearby + 1] && bloomed[nearby + 1] > bloomed[nearby + 2],
            "Bloom should spread the color of a one-pixel highlight");
        Check(bloomed[core] >= baseline[core] && bloomed[core] > bloomed[nearby] && bloomed[0] == baseline[0],
            "Bloom should preserve the bright core and distant pixels");
        Check(ReadColors<float>(hdr, GL_FLOAT) == original && hdr.ReadPickIndex(centerX, centerY) == 7,
            "Bloom must not write into the original HDR color or picking attachments");
        toneMap.Render(hdr, display, 0.0F, glow, 0.0F);
        Check(ReadColors<unsigned char>(display, GL_UNSIGNED_BYTE) == baseline,
            "Zero Bloom intensity must match the original tone mapping");

        settings.Threshold = 9.0F;
        glow = bloom.Render(hdr, settings);
        toneMap.Render(hdr, display, 0.0F, glow, settings.Intensity);
        Check(ReadColors<unsigned char>(display, GL_UNSIGNED_BYTE) == baseline,
            "A hard threshold above the source must remove the glow");

        settings.SoftKnee = 0.5F;
        glow = bloom.Render(hdr, settings);
        const auto softGlow = ReadColors<float>(*glow, GL_FLOAT);
        Check(softGlow[(12 * 33 + 16) * 4] > 0.0F, "Soft knee should retain a highlight just below the threshold");
        Check(glGetError() == GL_NO_ERROR, "OpenGL error during Bloom tests");
    }

    void TestMaterialsAndHDR(const MyEngine::SceneRenderer& renderer, MyEngine::Framebuffer& target,
        const std::filesystem::path& assets)
    {
        // 用无贴图模型验证默认纹理，再验证两个手选槽位的真实颜色输出。
        struct ScratchDirectory
        {
            std::filesystem::path Path;
            ~ScratchDirectory()
            {
                std::error_code ignored;
                for (const char* filename : {"quad.obj", "diffuse.ppm", "specular.ppm",
                    "materials.scene", "materials.scene.tmp", "legacy.scene", "lights.scene", "lights.scene.tmp",
                    "terrain.png", "terrain.scene", "terrain.scene.tmp", "terrain-v7.scene",
                    "terrain-disabled.scene", "terrain-disabled.scene.tmp",
                    "pbr.scene", "pbr.scene.tmp", "pbr-legacy.scene", "shadow.scene", "shadow.scene.tmp",
                    "shadow-legacy.scene", "local.scene", "local.scene.tmp", "local-invalid.scene",
                    "pcf.scene", "pcf.scene.tmp", "pcf-legacy.scene",
                    "pcss.scene", "pcss.scene.tmp", "pcss-legacy.scene", "csm.scene", "csm.scene.tmp", "csm-legacy.scene",
                    "constant.hdr", "ibl.scene", "ibl.scene.tmp", "atmosphere.scene", "atmosphere.scene.tmp",
                    "probes.scene", "probes.scene.tmp",
                    "normal-flat.ppm", "normal-up.ppm", "normal.scene", "normal.scene.tmp"})
                    std::filesystem::remove(Path / filename, ignored);
                std::filesystem::remove(Path, ignored);
            }
        };
        const auto scratchPath = std::filesystem::current_path() /
            ("myengine-material-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        Check(std::filesystem::create_directory(scratchPath), "Could not create material test directory");
        const ScratchDirectory scratch{scratchPath};
        const auto modelPath = scratch.Path / "quad.obj";
        std::ofstream(modelPath) <<
            "v -0.5 -0.5 0\nv 0.5 -0.5 0\nv 0.5 0.5 0\nv -0.5 0.5 0\n"
            "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\n"
            "f 1/1/1 2/2/1 3/3/1\nf 1/1/1 3/3/1 4/4/1\n";
        const auto diffuse = scratch.Path / "diffuse.ppm";
        const auto specular = scratch.Path / "specular.ppm";
        WritePixelTexture(diffuse, {0, 0, static_cast<char>(128)});
        WritePixelTexture(specular, {static_cast<char>(255), 0, 0});

        const auto model = std::make_shared<MyEngine::Model>(modelPath);
        MyEngine::Scene scene;
        MyEngine::TransformComponent pose;
        pose.Position.x = -0.8F;
        const auto left = scene.CreateEntity("Default material", pose, model);
        pose.Position.x = 0.8F;
        const auto right = scene.CreateEntity("Material override", pose, model);
        auto& overrides = scene.FindModel(right)->Overrides;
        overrides.DiffuseMap = std::make_shared<MyEngine::Texture2D>(diffuse);
        overrides.SpecularMap = std::make_shared<MyEngine::Texture2D>(specular);
        overrides.DiffuseTint = glm::vec3(1.0F, 1.0F, 0.5F);
        overrides.Shininess = 1.0F;

        MyEngine::RenderCamera camera;
        camera.Position = {0.0F, 0.0F, 3.0F};
        camera.View = glm::lookAt(camera.Position, glm::vec3(0.0F), glm::vec3(0.0F, 1.0F, 0.0F));
        camera.Projection = glm::ortho(-2.0F, 2.0F, -2.0F, 2.0F, 0.1F, 10.0F);
        MyEngine::RenderSettings settings;
        settings.DefaultLight.Direction = {0.0F, 0.0F, -1.0F};
        settings.AmbientLight = glm::vec3(0.5F);
        settings.DefaultLight.Diffuse = glm::vec3(0.0F);
        settings.DefaultLight.Specular = glm::vec3(0.5F);

        const auto file = scratch.Path / "materials.scene";
        MyEngine::SceneSerializer::Save(scene, file);
        auto loaded = MyEngine::SceneSerializer::Load(file);
        const auto* loadedLeft = loaded.FindModel(left);
        const auto* loadedRight = loaded.FindModel(right);
        Check(loadedLeft && loadedRight && loadedLeft->Asset == loadedRight->Asset, "Shared model was not restored");
        Check(loadedRight->Overrides.DiffuseMap && loadedRight->Overrides.SpecularMap &&
            loadedRight->Overrides.DiffuseMap->SourcePath() == diffuse &&
            loadedRight->Overrides.SpecularMap->SourcePath() == specular &&
            loadedRight->Overrides.DiffuseTint == overrides.DiffuseTint &&
            loadedRight->Overrides.Shininess == overrides.Shininess, "Material round trip failed");
        const auto snapshot = MyEngine::RenderSnapshot::Capture(loaded, camera, settings, 20);
        loaded.FindModel(right)->Overrides = {};
        loaded.Clear();
        const auto result = renderer.Render(snapshot, target);
        Check(result.ResolvePickIndex(target.ReadPickIndex(89, 64)) == right, "Material rendering broke picking");

        const auto pixels = ReadColors<unsigned char>(target, GL_UNSIGNED_BYTE);
        const auto offset = [&](int x) { return (64 * target.Width() + x) * 4; };
        const auto* neutral = pixels.data() + offset(38);
        const auto* colored = pixels.data() + offset(89);
        Check(neutral[0] >= 126 && neutral[0] <= 129 && neutral[0] == neutral[1] &&
            neutral[1] == neutral[2], "Missing maps must use white diffuse and black specular");
        Check(colored[0] > 100 && colored[1] == 0 && colored[2] >= 13 && colored[2] <= 15,
            "Material sampler binding or sRGB decode is incorrect");

        const auto legacyFile = scratch.Path / "legacy.scene";
        std::ofstream(legacyFile) << "MYENGINE_SCENE 4\n1\nentity \"Legacy\" 0 0 0 0 0 0 1 1 1 "
            << std::quoted(modelPath.generic_string()) << " 0 0 0\n";
        const auto legacy = MyEngine::SceneSerializer::Load(legacyFile);
        const auto& legacyOverrides = legacy.Entities().front().RenderModel.Overrides;
        Check(!legacyOverrides.DiffuseMap && !legacyOverrides.SpecularMap &&
            !legacyOverrides.DiffuseTint && !legacyOverrides.Shininess, "Legacy v4 did not inherit model materials");

        overrides = {};
        const auto sun = scene.CreateEntity("Sun", {});
        Check(scene.SetLight(sun, MyEngine::LightComponent{}), "Could not set directional light");
        scene.FindLight(sun)->Color = {1.0F, 0.0F, 0.0F};
        scene.FindLight(sun)->Intensity = 2.0F;
        MyEngine::TransformComponent pointPose;
        pointPose.Position = {0.8F, 0.0F, 1.0F};
        const auto lamp = scene.CreateEntity("Lamp", pointPose);
        const MyEngine::LightComponent point{.Type = MyEngine::LightType::Point,
            .Color = {0.0F, 0.0F, 1.0F}, .Intensity = 36.0F, .Range = 1.5F};
        Check(scene.SetLight(lamp, point), "Could not set point light");
        const auto lightFile = scratch.Path / "lights.scene";
        MyEngine::SceneSerializer::Save(scene, lightFile);
        auto lightingScene = MyEngine::SceneSerializer::Load(lightFile);
        const auto* restored = lightingScene.FindLight(lamp);
        Check(restored && restored->Type == point.Type && restored->Enabled && restored->Color == point.Color &&
            restored->Intensity == point.Intensity && restored->Range == point.Range, "Light v6 round trip failed");
        settings.AmbientLight = glm::vec3(0.0F);
        const auto lightFrame = MyEngine::RenderSnapshot::Capture(lightingScene, camera, settings, 21);
        lightingScene.FindLight(sun)->Enabled = false;
        lightingScene.FindTransform(lamp)->Position.x = 100.0F;

        MyEngine::Framebuffer hdr(128, 128, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
        MyEngine::Framebuffer display(128, 128, {.EnablePicking = false, .EnableDepth = false});
        const MyEngine::ToneMapPass toneMap(assets / "shaders/tonemap.vert", assets / "shaders/tonemap.frag");
        const auto lit = renderer.Render(lightFrame, hdr);
        const auto hdrPixels = ReadColors<float>(hdr, GL_FLOAT);
        const auto* hdrLeft = hdrPixels.data() + offset(38);
        const auto* hdrRight = hdrPixels.data() + offset(89);
        Check(std::abs(hdrLeft[0] - 2.0F) < 0.01F && hdrLeft[2] == 0.0F &&
            std::abs(hdrRight[0] - 2.0F) < 0.01F && hdrRight[2] > 3.9F && hdrRight[2] < 4.1F,
            "HDR must preserve directional and point contributions above one");

        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, 1, 1);
        toneMap.Render(hdr, display, 0.0F);
        Check(glIsEnabled(GL_SCISSOR_TEST) && glIsEnabled(GL_DEPTH_TEST), "Tone mapping did not restore GL state");
        glDisable(GL_SCISSOR_TEST);
        const auto displayed = ReadColors<unsigned char>(display, GL_UNSIGNED_BYTE);
        toneMap.Render(hdr, display, -2.0F);
        const auto dimmed = ReadColors<unsigned char>(display, GL_UNSIGNED_BYTE);
        Check(displayed[offset(89) + 2] > displayed[offset(89)] &&
            displayed[offset(89)] > dimmed[offset(89)] && dimmed[offset(89)] > 0,
            "Tone mapping did not preserve highlight differences or respond to exposure");
        Check(lit.ResolvePickIndex(hdr.ReadPickIndex(89, 64)) == right && display.ReadPickIndex(89, 64) == -1,
            "Tone mapping changed the scene picking result");

        const auto darkFrame = MyEngine::RenderSnapshot::Capture(lightingScene, camera, settings, 22);
        const auto dark = renderer.Render(darkFrame, hdr);
        const auto darkPixels = ReadColors<float>(hdr, GL_FLOAT);
        Check(dark.ResolvePickIndex(hdr.ReadPickIndex(89, 64)) == right &&
            darkPixels[offset(89)] == 0.0F && darkPixels[offset(89) + 2] == 0.0F,
            "Disabled or out-of-range lights contributed to the frame");
        Check(glGetError() == GL_NO_ERROR, "OpenGL error during HDR rendering");
        TestPBR(renderer, model, scratch.Path);
        TestNormalMapping(renderer, model, scratch.Path);
        TestEnvironmentLighting(renderer, model, scratch.Path, assets);
        TestReflectionProbes(renderer, model, scratch.Path);
        TestAtmosphere(renderer, model, scratch.Path);
        TestShadows(renderer, model, scratch.Path);
        TestLocalShadows(renderer, model, scratch.Path);
        TestMultipleShadows(renderer, model);
        TestAdjustablePCF(renderer, model, scratch.Path);
        TestPCSS(renderer, model, scratch.Path);
        TestCSM(renderer, model, scratch.Path);
        TestTerrain(renderer, target, scratch.Path);
    }
}

// 桌面集成测试：使用真实模型、Shader 和整数附件验证快照隔离与拾取。
int main(int argc, char** argv)
{
    try
    {
        if (argc != 2) throw std::runtime_error("Expected the Sandbox assets directory");
        const std::filesystem::path assets(argv[1]);
        auto window = MyEngine::Window::Create({"Render snapshot tests", 320, 240, false});
        MyEngine::SceneRenderer renderer(assets / "shaders/model.vert", assets / "shaders/model.frag",
            assets / "shaders/shadow.vert", assets / "shaders/shadow.frag");
        MyEngine::Framebuffer target(128, 128);
        std::weak_ptr<const MyEngine::Model> resourceLifetime;

        {
            auto model = std::make_shared<MyEngine::Model>(assets / "models/cube/cube.obj");
            resourceLifetime = model;
            MyEngine::Scene scene;
            scene.CreateEntity("No model", {});
            MyEngine::TransformComponent transform;
            transform.Position.x = -0.8F;
            const auto left = scene.CreateEntity("Left", transform, model);
            transform.Position.x = 0.8F;
            const auto right = scene.CreateEntity("Right", transform, model);

            MyEngine::RenderCamera camera;
            camera.Position = {0.0F, 0.0F, 3.0F};
            camera.View = glm::lookAt(camera.Position, glm::vec3(0.0F), glm::vec3(0.0F, 1.0F, 0.0F));
            camera.Projection = glm::ortho(-2.0F, 2.0F, -2.0F, 2.0F, 0.1F, 10.0F);
            MyEngine::RenderSettings settings;
            const auto original = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 10);
            Check(original.Items().size() == 2, "Entities without models must be skipped");

            settings.EnablePicking = false;
            const auto runtime = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 11);
            settings.EnablePicking = true;
            // 模拟下一帧逻辑：移动、删除实体，然后清空场景并释放外部资源引用。
            scene.FindTransform(left)->Position.x = 100.0F;
            Check(scene.DestroyEntity(right), "Failed to remove entity");
            const auto changed = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 12);
            scene.Clear();
            const auto empty = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 13);
            model.reset();
            camera.Position.x = 99.0F;
            camera.View = glm::mat4(0.0F);
            settings.AmbientLight = glm::vec3(0.0F);
            settings.ClearColor = {1.0F, 0.0F, 0.0F, 1.0F};

            Check(!resourceLifetime.expired(), "Snapshot must keep the model alive");
            Check(original.Items()[0].WorldTransform[3].x == -0.8F,
                "Scene mutations leaked into captured transforms");
            Check(original.Camera().Position.x == 0.0F && original.Settings().EnablePicking &&
                original.Settings().AmbientLight.x == 0.35F && original.Settings().ClearColor[0] == 0.1F,
                "Camera or settings were not captured by value");

            window->BeginFrame();
            glViewport(3, 4, 200, 150);
            const auto result = renderer.Render(original, target);
            Check(result.FrameNumber == 10, "Frame number must accompany picking results");
            Check(result.ResolvePickIndex(target.ReadPickIndex(38, 64)) == left &&
                result.ResolvePickIndex(target.ReadPickIndex(89, 64)) == right,
                "Snapshot must draw the original objects after scene destruction");
            Check(target.ReadPickIndex(0, 0) == -1 && result.ResolvePickIndex(-1) == 0 &&
                result.ResolvePickIndex(2) == 0, "Invalid picking indices must resolve to no entity");
            GLint viewport[4]{};
            glGetIntegerv(GL_VIEWPORT, viewport);
            GLint framebuffer = -1;
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &framebuffer);
            Check(viewport[0] == 3 && viewport[1] == 4 && viewport[2] == 200 &&
                viewport[3] == 150 && framebuffer == 0, "Renderer did not restore the drawing target");

            const auto runtimeResult = renderer.Render(runtime, target);
            Check(runtimeResult.FrameNumber == 11 && runtimeResult.PickEntities.empty() &&
                target.ReadPickIndex(38, 64) == -1, "Runtime rendering must disable picking");
            const auto changedResult = renderer.Render(changed, target);
            Check(changedResult.PickEntities.size() == 1 && target.ReadPickIndex(38, 64) == -1 &&
                target.ReadPickIndex(89, 64) == -1, "New snapshot did not reflect scene changes");

            // 再次绘制旧快照，证明渲染器没有依赖实时 Scene 或上一帧映射。
            const auto repeated = renderer.Render(original, target);
            Check(repeated.ResolvePickIndex(target.ReadPickIndex(89, 64)) == right,
                "Old snapshot changed after rendering newer snapshots");
            const auto emptyResult = renderer.Render(empty, target);
            Check(emptyResult.PickEntities.empty() && target.ReadPickIndex(89, 64) == -1,
                "Empty scene retained stale picking pixels");
            Check(glGetError() == GL_NO_ERROR, "OpenGL error during snapshot rendering");
        }
        Check(resourceLifetime.expired(), "Snapshot retained the resource after destruction");
        TestMaterialsAndHDR(renderer, target, assets);
        TestBloom(assets / "shaders");
        TestSSAO(renderer, assets);
        TestMSAA(renderer);
        MyEngine::Log::Info("Render snapshot tests passed: isolation, lifetime, drawing, picking and state restoration.");
        MyEngine::Log::Info("Material, lighting and HDR tests passed: sRGB, v6 round trip, light range, exposure and picking.");
        MyEngine::Log::Info("Terrain tests passed: grid, picking, v7/v8 scenes and transformed heightfield collision.");
        MyEngine::Log::Info("PBR and shadow tests passed: Phong/PBR shadows, occluder removal, v9/v10 scenes and GL state.");
        MyEngine::Log::Info("Point/spot shadows passed: cube faces, cones, v11, isolation and simultaneous lights.");
        MyEngine::Log::Info("Multiple shadows passed: independent per-light layers, deletion, disable and snapshots.");
        MyEngine::Log::Info("Adjustable PCF passed: hard shadows, radius, all quality levels, snapshots and v11/v12 scenes.");
        MyEngine::Log::Info("PCSS passed: three light types, contact hardening, zero size, quality, snapshots and v12/v13 scenes.");
        MyEngine::Log::Info("CSM passed: splits, blend coverage, stabilization, external casters, fade, debug colors and v14 scenes.");
        return 0;
    }
    catch (const std::exception& error)
    {
        MyEngine::Log::Error(error.what());
        return 1;
    }
}
