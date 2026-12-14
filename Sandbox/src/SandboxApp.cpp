// 文件职责：实现客户端应用工厂、游戏 Layer 和编辑器主界面，将引擎模块组合成可运行的 Sandbox。
// 协调默认场景、资源与组件编辑、视口拾取和移动手柄、相机输入、灯光阴影设置及 Play/Stop。

#include <MyEngine/Core/Application.h>
#include <MyEngine/Core/Events/ApplicationEvent.h>
#include <MyEngine/Core/Events/KeyEvent.h>
#include <MyEngine/Core/Events/MouseEvent.h>
#include <MyEngine/Core/Layer.h>
#include <MyEngine/Core/Log.h>
#include <MyEngine/ImGui/ImGuiLayer.h>
#include <imgui.h>
#include <MyEngine/Core/Input.h>
#include <cstdint>
#include <memory>
#include <string>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <MyEngine/Renderer/SceneRenderer.h>
#include <vector>
#include <stdexcept>
#include <MyEngine/Renderer/Texture2D.h>
#include <MyEngine/Renderer/Model.h>
#include <MyEngine/Scene/Scene.h>
#include <MyEngine/Scene/NativeScript.h>
#include <MyEngine/Scene/SceneSerializer.h>
#include <filesystem>
#include <utility>
#include <unordered_map>
#include <glm/gtc/type_ptr.hpp>
#include <MyEngine/Renderer/Framebuffer.h>
#include <MyEngine/Renderer/BloomPass.h>
#include <MyEngine/Renderer/ToneMapPass.h>
#include <MyEngine/Scene/SceneRuntime.h>
#include "Editor/EditorCamera.h"
#include "Editor/EditorDockspace.h"
#include "Editor/DefaultScene.h"
#include "Editor/ForestScene.h"
#include "Editor/EditorGizmos.h"
#include "Editor/AnimationPreview.h"
#include "Editor/AnimatorInspector.h"

#include <optional>
namespace {

class RotateScript final : public MyEngine::NativeScript
{
public:
    RotateScript(MyEngine::Scene& scene, MyEngine::EntityID entity, float degreesPerSecond)
        : NativeScript(scene, entity), m_DegreesPerSecond(degreesPerSecond)
    {
    }

    void OnUpdate(MyEngine::Timestep timestep) override
    {
        if (auto* transform = FindTransform())
        {
            transform->RotationDegrees.y = static_cast<float>(std::remainder(
                static_cast<double>(transform->RotationDegrees.y) +
                    static_cast<double>(m_DegreesPerSecond) * timestep.Seconds(),
                360.0));
        }
    }

private:
    float m_DegreesPerSecond;
};

// 客户端游戏层：引擎调用生命周期函数，本层提供具体的演示行为。
class GameLayer final : public MyEngine::Layer
{
public:
    explicit GameLayer(bool smokeTest = false)
        : Layer("GameLayer"), m_SmokeTest(smokeTest)
    {
    }

    // 挂载时执行一次；测试模式主动改变窗口尺寸，验证真实回调。
    void OnAttach() override
    {
        MyEngine::Log::Info("Attached ", Name(), ". Resize, type, click, scroll; Esc closes the window.");
        auto& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        io.ConfigDockingWithShift = false;
        // VS 运行时保存在 Sandbox 工作目录。冒烟测试使用临时布局，避免覆盖用户设置。
        if (!m_SmokeTest)
            io.IniFilename = "SandboxEditor.ini";
        if (m_SmokeTest) MyEngine::Application::Get().GetWindow().SetSize(800, 450);
        m_SceneRenderer = std::make_unique<MyEngine::SceneRenderer>(
            "assets/shaders/model.vert",
            "assets/shaders/model.frag",
            "assets/shaders/shadow.vert", "assets/shaders/shadow.frag");
        // 视口使用固定的离屏分辨率，两个实体共享一份已上传的背包资源。
        m_SceneFramebuffer = std::make_unique<MyEngine::Framebuffer>(960, 540,
            MyEngine::FramebufferOptions{.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
        m_ViewportFramebuffer = std::make_unique<MyEngine::Framebuffer>(960, 540,
            MyEngine::FramebufferOptions{.EnablePicking = false, .EnableDepth = false});
        m_ToneMapPass = std::make_unique<MyEngine::ToneMapPass>(
            "assets/shaders/tonemap.vert", "assets/shaders/tonemap.frag");
        m_BloomPass = std::make_unique<MyEngine::BloomPass>("assets/shaders");
        m_BackpackAsset = std::make_shared<MyEngine::Model>(
            "assets/models/backpack/backpack.obj");

        m_Scene = Sandbox::CreateForestScene("assets", m_BackpackAsset);
        m_EditorCamera.SetPose(Sandbox::ForestViewPosition, -90.0F, -4.0F);
        MyEngine::TransformComponent demoPose;
        demoPose.Position = {3.2F, -2.0F, 33.0F};
        const auto demo = m_Scene.CreateEntity("Skeletal Animation Demo", demoPose,
            FindOrLoadModel("assets/models/skinning-demo/bending-strip.gltf"));
        m_Scene.FindModel(demo)->Overrides.DiffuseTint = glm::vec3(0.10F, 0.68F, 0.86F);
        EnsurePlayerSpawn(m_Scene);
        if (m_SmokeTest)
        {
            m_AnimationPreview.Open(m_PlayerModel);
            const auto& entities = m_Scene.Entities();
            const auto probe = std::find_if(entities.begin(), entities.end(),
                [](const auto& entity) { return entity.ReflectionProbe.has_value(); });
            if (probe != entities.end()) m_PendingProbeBake = probe->ID;
        }
        RefreshAssetFiles();


    }

    // 每帧由 Application::Run 自动调用，累计时间用于标题统计和自动退出。
    void OnUpdate(MyEngine::Timestep timestep) override
    {
        BakePendingReflectionProbe();
        m_LastFrameMs = timestep.Milliseconds();
        ++m_FrameCount;
        m_Elapsed += timestep.Seconds();
        m_TotalElapsed += timestep.Seconds();
        if (m_SmokeTest && m_TotalElapsed >= 2.0F)
        {
            if (!m_AnimationPreview.HasRendered())
                throw std::runtime_error("Animation Preview did not render during the Sandbox smoke test.");
            if (!m_AnimatorInspector.GraphDrawn())
                throw std::runtime_error("Animator Graph did not draw during the Sandbox smoke test.");
            const auto* probe = m_Scene.FindReflectionProbe(m_ProbeStatusEntity);
            if (!probe || !probe->BakedAsset)
                throw std::runtime_error("Forest reflection probe bake failed: " + m_ProbeStatus);
            MyEngine::Application::Get().GetWindow().RequestClose();
        }
        // 显示约一秒区间内的帧数；这是演示用近似 FPS，不是精密性能统计。
        if (m_Elapsed >= 1.0F)
        {
            // auto& 借用窗口，不复制对象、不接管窗口所有权。
            auto& window = MyEngine::Application::Get().GetWindow();
            window.SetTitle("MyEngine Sandbox | FPS " + std::to_string(m_FrameCount)
                + " | " + std::to_string(window.Width()) + " x " + std::to_string(window.Height())
                + " | Mouse " + std::to_string(static_cast<int>(m_MouseX)) + ", "
                + std::to_string(static_cast<int>(m_MouseY)) + " | Esc to close");
            m_FrameCount = 0;
            m_Elapsed = 0.0F;
        }
        UpdateMouseCapture();
        if (m_Runtime.ActiveScene())
        {
            try
            {
                const auto input = m_Runtime.GetPlayerState()
                    ? Sandbox::ReadPlayerControls(m_PlayerLook, MyEngine::Application::Get().GetWindow().IsFocused())
                    : MyEngine::PlayerInput{};
                m_Runtime.Update(timestep, input);
            }
            catch (const std::exception& error)
            {
                StopPlay();
                m_RuntimeStatus = error.what();
            }
        }
        else
            UpdateMovement(timestep);

        const auto* runtimeScene = m_Runtime.ActiveScene();
        const bool playing = runtimeScene != nullptr;
        const MyEngine::Scene& renderScene = playing ? *runtimeScene : m_Scene;
        const auto& window = MyEngine::Application::Get().GetWindow();
        if (window.Width() == 0 || window.Height() == 0)
            return;

        // 投影比例取自场景绘制目标，面板拉伸时仍按这个比例显示。
        const float aspect = static_cast<float>(m_SceneFramebuffer->Width()) /
            static_cast<float>(m_SceneFramebuffer->Height());
        auto camera = m_EditorCamera.BuildRenderCamera(aspect);
        if (playing || m_PreviewPrimaryCamera)
        {
            if (const auto* entity = renderScene.PrimaryCamera())
            {
                auto pose = entity->Transform;
                pose.Scale = glm::vec3(1.0F);

                // 相机姿态把本地坐标变成世界坐标，视图矩阵使用其逆变换。
                const auto& lens = *entity->Camera;
                camera.Position = pose.Position;
                camera.View = glm::inverse(pose.Matrix());
                if (const auto player = m_Runtime.GetPlayerState())
                {
                    // 保留主相机的镜头设置，两种视角都跟随角色的实际脚底位置。
                    const glm::vec3 up(0, 1, 0);
                    const auto forward = m_PlayerLook.Forward();
                    const auto eye = player->Feet + up * 1.62F;
                    if (m_PlayerThirdPerson)
                    {
                        const auto pivot = player->Feet + up * (m_PlayerSettings.Height * 0.55F);
                        camera.Position = pivot - forward * 3.5F + up * 0.45F;
                        camera.Position.y = std::max(camera.Position.y, player->Feet.y + 0.35F);
                        camera.View = glm::lookAt(camera.Position, pivot, up);
                    }
                    else
                    {
                        camera.Position = eye;
                        camera.View = glm::lookAt(eye, eye + forward, up);
                    }
                }
                camera.Projection = glm::perspective(glm::radians(lens.FovDegrees),
                    aspect, lens.NearClip, lens.FarClip);
            }
        }
        // 先完成逻辑更新，再复制本帧渲染数据；仍在当前线程同步绘制。
        MyEngine::RenderSettings settings;
        settings.ClearColor = window.ClearColor();
        settings.EnablePicking = !playing;
        settings.DebugCascades = !playing && m_DebugCascades;
        settings.SSAO = m_SSAO;
        settings.MSAASamples = m_MSAASamples;
        settings.Visibility = m_VisibilityMode;
        settings.InspectReflectionWeights = m_SelectedEntity;
        if (!playing && m_SoloSelectedLight && m_Scene.FindLight(m_SelectedEntity))
        {
            settings.IsolatedLight = m_SelectedEntity;
            settings.AmbientLight = glm::vec3(0.03F);
        }
        std::unordered_map<MyEngine::EntityID, MyEngine::AnimationPlayback> editorPoses;
        if (!playing)
        {
            // 编辑状态显示初始站姿而不是 T 姿势，不推进游戏动画或物理。
            if (const auto* spawn = m_Scene.PlayerSpawn())
            {
                const auto& model = spawn->RenderModel.Asset;
                if (model == m_PlayerModel && m_PlayerIdlePose)
                {
                    MyEngine::AnimationPlayback playback;
                    playback.Asset = model;
                    playback.Pose = *m_PlayerIdlePose;
                    editorPoses.emplace(spawn->ID, std::move(playback));
                }
            }
        }
        const auto snapshot = MyEngine::RenderSnapshot::Capture(
            renderScene, camera, settings, ++m_RenderFrameNumber, playing ? &m_Runtime.Animations() : &editorPoses);

        // 手柄使用快照中的相机，保证与正在显示的画面一致。
        m_SceneViewProjection = snapshot.Camera().Projection * snapshot.Camera().View;
        m_LastRenderResult = m_SceneRenderer->Render(snapshot, *m_SceneFramebuffer);
        const auto* bloom = m_BloomPass->Render(*m_SceneFramebuffer, m_Bloom);
        m_ToneMapPass->Render(*m_SceneFramebuffer, *m_ViewportFramebuffer, m_ExposureEV, bloom, m_Bloom.Intensity);
        m_RenderedRuntimeFrame = playing;
    }

    // 即时模式 UI：每帧描述控件，ImGui 保存交互状态并生成绘制命令。
    void OnImGuiRender() override
    {
        Sandbox::EditorDockspace::Draw();
        if (ImGui::Begin(Sandbox::EditorDockspace::Debug))
        {
            if (m_TextureTest)
            {
                ImGui::Separator();
                ImGui::Text("Model diffuse texture");

                // 当前项目的 ImGui 1.87 用 ImTextureID 传递纹理编号。
                // OpenGL 后端会将它还原为纹理对象编号，不会解引用该地址。
                const auto textureID = reinterpret_cast<ImTextureID>(
                    static_cast<std::uintptr_t>(
                        m_TextureTest->RendererID()));

                ImGui::Image(textureID, ImVec2(180.0F, 180.0F));
            }

            auto& app = MyEngine::Application::Get();
            auto& window = app.GetWindow();
            const auto& io = ImGui::GetIO();
            ImGui::Text("FPS: %.1f | Frame: %.3f ms", io.Framerate, m_LastFrameMs);
            int visibilityMode = static_cast<int>(m_VisibilityMode);
            if (ImGui::Combo("Visibility", &visibilityMode, "All\0Linear AABB\0BVH\0"))
                m_VisibilityMode = static_cast<MyEngine::VisibilityMode>(visibilityMode);
            const auto& visibility = m_LastRenderResult.Visibility;
            ImGui::Text("Camera items: %zu / %zu", visibility.CameraItems, visibility.Items);
            ImGui::Text("Draws: color %zu | shadow %zu", visibility.ColorDraws, visibility.ShadowDraws);
            ImGui::Text("Box tests: camera %zu | shadow %zu", visibility.CameraBoxTests, visibility.ShadowBoxTests);
            ImGui::Text("Visibility: %.3f ms query + %.3f ms update%s",
                visibility.QueryMs, visibility.PrepareMs, visibility.Rebuilt ? " (rebuild)" : "");
            ImGui::Text("Window: %u x %u", window.Width(), window.Height());
            int mouseLookInput = static_cast<int>(m_MouseLookInput);
            if (ImGui::Combo("Mouse Look Input", &mouseLookInput, "Auto\0Relative Capture\0Remote Drag\0"))
            {
                SetMouseLook(false);
                m_MouseLookInput = static_cast<MyEngine::MouseLookInput>(mouseLookInput);
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Remote Drag keeps the cursor visible and avoids recentering.");
            auto color = window.ClearColor();
            // 控件直接修改颜色值，下一帧 BeginFrame 使用新值清屏。
            if (ImGui::ColorEdit3("Background", color.data())) window.SetClearColor(color);
            bool blockEvents = app.GetImGuiLayer().BlockEvents();
            if (ImGui::Checkbox("Block captured input", &blockEvents))
                app.GetImGuiLayer().SetBlockEvents(blockEvents);
            ImGui::TextWrapped("UI captures mouse: %s | keyboard: %s",
                io.WantCaptureMouse ? "yes" : "no", io.WantCaptureKeyboard ? "yes" : "no");
            ImGui::InputText("Input test", m_InputText, sizeof(m_InputText));
            ImGui::TextWrapped("Type here: keyboard/text events should not reach GameLayer.");
            ImGui::TextWrapped("Game received: keyboard %u | mouse %u", m_KeyboardEvents, m_MouseEvents);
            ImGui::Checkbox("Show ImGui demo", &m_ShowDemo);
            ImGui::Separator();
            if (ImGui::Button("Exit application")) window.RequestClose();
            ImGui::TextWrapped("Click the background to return input to the game, then Esc exits.");

            ImGui::Separator();

            const auto& position = m_EditorCamera.Position();
            ImGui::Text("Position: %.2f, %.2f, %.2f", position.x, position.y, position.z);

            ImGui::Text(
                "Yaw: %.1f | Pitch: %.1f",
                m_EditorCamera.Yaw(), m_EditorCamera.Pitch());

            ImGui::Text(
                "Mouse look: %s",
                m_MouseLook ? "ON" : "OFF");

            ImGui::TextWrapped(
                "Hold right mouse over the scene to look. "
                "WASD moves. Esc releases mouse look.");

            ImGui::Separator();
        }
        // 即使 Begin 返回 false（面板折叠），也必须配对 End。
        ImGui::End();
        DrawContentBrowser();
        DrawSceneHierarchy();
        DrawInspector();
        if (m_SmokeTest && m_AnimationPreview.HasRendered() && !m_AnimatorInspector.GraphDrawn())
        {
            m_SelectedEntity = m_Scene.PlayerSpawn()->ID;
            m_AnimatorInspector.OpenGraph();
        }
        m_AnimatorInspector.DrawGraph(m_Scene, m_Runtime, m_SelectedEntity);
        DrawSceneViewport();
        DrawSSAOPreview();
        m_AnimationPreview.Draw(*m_SceneRenderer, *m_ToneMapPass);
        if (m_ShowDemo) ImGui::ShowDemoWindow(&m_ShowDemo);
    }

    // 事件同步借用；handler 返回 false 允许其他层继续接收，true 表示消费。
    void OnEvent(MyEngine::Event& event) override
    {
        // UI 层消费的事件不会到达这里；计数可直观看到输入隔离的效果。
        if (event.IsInCategory(MyEngine::EventCategoryKeyboard)) ++m_KeyboardEvents;
        if (event.IsInCategory(MyEngine::EventCategoryMouse)) ++m_MouseEvents;
        MyEngine::EventDispatcher dispatcher(event);
        dispatcher.Dispatch<MyEngine::WindowResizeEvent>([this](MyEngine::WindowResizeEvent& resizeEvent) {
            // 窗口或远程桌面尺寸变化后，下一次右键拖拽建立新的鼠标基准。
            SetMouseLook(false);
            MyEngine::Log::Info(
                "Game layer received resize: ", resizeEvent.Width(), " x ", resizeEvent.Height());
            return false;
        });
        dispatcher.Dispatch<MyEngine::WindowFocusEvent>([this](const MyEngine::WindowFocusEvent& focus) {
            if (!focus.Focused())
                SetMouseLook(false);
            return false;
        });
        dispatcher.Dispatch<MyEngine::KeyPressedEvent>([this](MyEngine::KeyPressedEvent& key) {
            MyEngine::Log::Info("Key pressed: ", key.Key(), ", repeat: ", key.IsRepeat());
            if (key.Key() == MyEngine::Key::Escape)
            {
                if (m_MouseLook)
                    SetMouseLook(false);
                else if (!m_Runtime.GetPlayerState())
                    MyEngine::Application::Get().GetWindow().RequestClose();

                return true;
            }
            return false;
        });
        dispatcher.Dispatch<MyEngine::KeyReleasedEvent>([](MyEngine::KeyReleasedEvent& key) {
            MyEngine::Log::Info("Key released: ", key.Key());
            return false;
        });
        dispatcher.Dispatch<MyEngine::KeyTypedEvent>([](MyEngine::KeyTypedEvent& key) {
            MyEngine::Log::Info("Text codepoint: ", key.Codepoint());
            return false;
        });
        // 高频鼠标移动只记录坐标，在标题更新时显示，避免控制台刷屏。
        dispatcher.Dispatch<MyEngine::MouseMovedEvent>(
            [this](MyEngine::MouseMovedEvent& mouse)
            {
                // 保留原来的标题坐标更新。
                m_MouseX = mouse.X();
                m_MouseY = mouse.Y();

                if (!m_MouseLook)
                    return false;

                if (m_Runtime.GetPlayerState())
                    m_PlayerLook.OnMouseMoved(mouse.X(), mouse.Y());
                else
                    m_EditorCamera.OnMouseMoved(mouse.X(), mouse.Y());
                return true;
            });
        dispatcher.Dispatch<MyEngine::MouseScrolledEvent>([](MyEngine::MouseScrolledEvent& mouse) {
            MyEngine::Log::Info("Scroll: ", mouse.XOffset(), ", ", mouse.YOffset());
            return false;
        });
        dispatcher.Dispatch<MyEngine::MouseButtonPressedEvent>(
            [this](MyEngine::MouseButtonPressedEvent& mouse)
            {
                MyEngine::Log::Info("Mouse pressed: ", mouse.Button());

                return false;
            });
        dispatcher.Dispatch<MyEngine::MouseButtonReleasedEvent>(
            [this](MyEngine::MouseButtonReleasedEvent& mouse)
            {
                MyEngine::Log::Info("Mouse released: ", mouse.Button());

                if (mouse.Button() == MyEngine::MouseButton::Right &&
                    m_MouseLook)
                {
                    SetMouseLook(false);
                    return true;
                }

                return false;
            });
    }

    // 卸载时应用和窗口仍然存活，可进行需要窗口上下文的清理。
    void OnDetach() override
    {
        StopPlay();
        m_AnimationPreview.Reset();
        m_PlayerIdlePose.reset();
        m_Scene.Clear();
        m_SelectedEntity = 0;
        m_BackpackAsset.reset();
        m_PlayerModel.reset();
        m_LastRenderResult = {};
        m_SceneRenderer.reset();
        m_BloomPass.reset();
        m_ToneMapPass.reset();
        m_ViewportFramebuffer.reset();
        m_SceneFramebuffer.reset();
        m_TextureTest.reset();
        auto& window = MyEngine::Application::Get().GetWindow();
        window.SetCursorCaptured(false);
        MyEngine::Log::Info("Detached ", Name(), ", live window: ", window.Width(), " x ", window.Height());
    }

private:
    std::uint32_t m_FrameCount = 0;
    float m_Elapsed = 0.0F;
    double m_MouseX = 0.0, m_MouseY = 0.0;
    bool m_SmokeTest = false;
    float m_TotalElapsed = 0.0F;
    float m_LastFrameMs = 0.0F;
    std::uint32_t m_KeyboardEvents = 0, m_MouseEvents = 0;
    char m_InputText[128] = {};
    bool m_ShowDemo = false;

    Sandbox::EditorCamera m_EditorCamera;
    Sandbox::CameraLook m_PlayerLook;
    MyEngine::PlayerSettings m_PlayerSettings{.SpawnFeet = {-0.5F, -1.95F, 21.0F}};
    bool m_PlayerThirdPerson = true;
    std::shared_ptr<const MyEngine::Model> m_PlayerModel;
    std::optional<MyEngine::AnimationPose> m_PlayerIdlePose;
    Sandbox::AnimationPreview m_AnimationPreview;
    Sandbox::AnimatorInspector m_AnimatorInspector;
    bool m_MouseLook = false;
    MyEngine::MouseLookInput m_MouseLookInput = MyEngine::MouseLookInput::Automatic;

    std::unique_ptr<MyEngine::Texture2D> m_TextureTest;
    std::unique_ptr<MyEngine::SceneRenderer> m_SceneRenderer;
    std::unique_ptr<MyEngine::Framebuffer> m_SceneFramebuffer;
    std::unique_ptr<MyEngine::Framebuffer> m_ViewportFramebuffer;
    std::unique_ptr<MyEngine::ToneMapPass> m_ToneMapPass;
    std::unique_ptr<MyEngine::BloomPass> m_BloomPass;
    MyEngine::BloomSettings m_Bloom;
    MyEngine::SSAOSettings m_SSAO;
    bool m_ShowSSAOPreview = false;
    int m_MSAASamples = 1;
    MyEngine::VisibilityMode m_VisibilityMode = MyEngine::VisibilityMode::BVH;
    float m_ExposureEV = 0.0F;
    bool m_SoloSelectedLight = false;
    bool m_DebugCascades = false;
    MyEngine::Scene m_Scene;
    MyEngine::SceneRuntime m_Runtime;
    bool m_RenderedRuntimeFrame = false;
    std::string m_RuntimeStatus;
    bool m_PreviewPrimaryCamera = false;
    const std::filesystem::path m_SceneFile{"Sandbox.scene"};
    std::string m_SceneFileStatus;
    char m_EnvironmentPath[4096] = "assets/environments/studio.hdr";
    std::string m_EnvironmentStatus;
    std::vector<std::filesystem::path> m_ModelFiles;
    std::vector<std::filesystem::path> m_TextureFiles;
    std::unordered_map<std::filesystem::path, std::weak_ptr<const MyEngine::Texture2D>> m_MaterialTextures;
    std::string m_MaterialStatus;
    MyEngine::TerrainSettings m_TerrainDraft;
    MyEngine::EntityID m_TerrainDraftEntity = 0;
    std::string m_TerrainStatus;
    std::filesystem::path m_SelectedModelFile;
    std::string m_ContentBrowserStatus;
    // 场景删空后也要保留这份资源，Add Backpack 才能继续创建实例。
    std::shared_ptr<const MyEngine::Model> m_BackpackAsset;
    MyEngine::EntityID m_SelectedEntity = 0;
    MyEngine::EntityID m_PendingProbeBake = 0;
    MyEngine::EntityID m_ProbeStatusEntity = 0;
    std::string m_ProbeStatus;
    MyEngine::SceneRenderResult m_LastRenderResult;
    std::uint64_t m_RenderFrameNumber = 0;
    glm::mat4 m_SceneViewProjection{1.0F};

    struct TranslationDrag
    {
        MyEngine::EntityID Entity = 0;
        int Axis = 0;
        glm::vec3 StartPosition{0.0F};
        glm::vec2 StartMouse{0.0F};
        glm::vec2 ScreenAxis{0.0F};
        float WorldLength = 0.0F;
        float OriginW = 0.0F;
        float EndW = 0.0F;
    };
    TranslationDrag m_TranslationDrag;
    void RefreshAssetFiles()
    {
        try
        {
            const std::filesystem::path root{"assets"};
            std::vector<std::filesystem::path> models;
            std::vector<std::filesystem::path> textures;
            for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
            {
                if (!entry.is_regular_file())
                    continue;

                auto extension = entry.path().extension().u8string();
                std::transform(extension.begin(), extension.end(), extension.begin(),
                    [](unsigned char character) {
                        return static_cast<char8_t>(std::tolower(character));
                    });
                if (extension == u8".obj" || extension == u8".gltf" || extension == u8".glb")
                    models.push_back(entry.path().lexically_normal());
                else if (extension == u8".png" || extension == u8".jpg" || extension == u8".jpeg" ||
                    extension == u8".bmp" || extension == u8".tga" || extension == u8".pgm" || extension == u8".ppm")
                    textures.push_back(entry.path().lexically_normal());
            }

            // 只有扫描成功后才替换列表，刷新后按路径保留仍存在的选中项。
            std::sort(models.begin(), models.end());
            std::sort(textures.begin(), textures.end());
            m_ModelFiles = std::move(models);
            m_TextureFiles = std::move(textures);
            if (std::find(m_ModelFiles.begin(), m_ModelFiles.end(), m_SelectedModelFile) ==
                m_ModelFiles.end())
            {
                m_SelectedModelFile.clear();
            }
            m_ContentBrowserStatus.clear();
        }
        catch (const std::filesystem::filesystem_error& error)
        {
            m_ContentBrowserStatus = error.what();
        }
    }

    std::shared_ptr<const MyEngine::Model> FindOrLoadModel(
        const std::filesystem::path& path) const
    {
        const auto source = path.lexically_normal();
        // 优先复用当前场景的资源，包括从场景文件恢复的模型。
        for (const auto& entity : m_Scene.Entities())
        {
            const auto& asset = entity.RenderModel.Asset;
            if (asset && asset->SourcePath() == source)
                return asset;
        }

        if (m_BackpackAsset && m_BackpackAsset->SourcePath() == source)
            return m_BackpackAsset;

        return std::make_shared<MyEngine::Model>(source);
    }

    void DrawSunControls()
    {
        const auto* sun = m_Scene.SkySun();
        if (!sun)
        {
            ImGui::TextDisabled("Add or enable a directional light to edit the sun.");
            return;
        }

        ImGui::TextWrapped("Sun: %s", sun->Name.c_str());
        auto pose = sun->Transform;
        pose.Scale = glm::vec3(1.0F);
        const glm::vec3 towardSun = glm::normalize(glm::vec3(pose.Matrix()[2]));
        float elevation = glm::degrees(std::asin(std::clamp(towardSun.y, -1.0F, 1.0F)));
        float azimuth = glm::length(glm::vec2(towardSun.x, towardSun.z)) > 0.0001F
            ? glm::degrees(std::atan2(towardSun.x, towardSun.z))
            : std::remainder(pose.RotationDegrees.y, 360.0F);
        ImGui::SetNextItemWidth(180.0F);
        const bool elevationChanged = ImGui::SliderFloat("Sun Elevation", &elevation, -90.0F, 90.0F,
            "%.1f deg", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetNextItemWidth(180.0F);
        const bool azimuthChanged = ImGui::SliderFloat("Sun Azimuth", &azimuth, -180.0F, 180.0F,
            "%.1f deg", ImGuiSliderFlags_AlwaysClamp);
        if (elevationChanged || azimuthChanged)
        {
            // 方向光沿局部 -Z 发射；太阳位于反方向，所以仰角对应负的 X 旋转。
            m_Scene.FindTransform(sun->ID)->RotationDegrees = {-elevation, azimuth, 0.0F};
        }
    }

    void DrawHDREnvironmentControls(MyEngine::SceneEnvironment& environment)
    {
        ImGui::InputTextWithHint("##HDRPath", "Radiance .hdr panorama path", m_EnvironmentPath, sizeof(m_EnvironmentPath));
        ImGui::SameLine();
        if (ImGui::Button("Load HDR"))
        {
            try
            {
                const std::string text(m_EnvironmentPath);
                auto source = std::filesystem::path(std::u8string(text.begin(), text.end())).lexically_normal();
                auto asset = m_SceneRenderer->LoadEnvironment(source);
                environment.SourcePath = std::move(source);
                environment.Asset = std::move(asset);
                environment.Enabled = true;
                m_EnvironmentStatus.clear();
            }
            catch (const std::exception& error)
            {
                m_EnvironmentStatus = error.what();
            }
        }

        if (environment.Asset)
        {
            ImGui::SameLine();
            if (ImGui::Button("Remove HDR"))
            {
                environment.Asset.reset();
                environment.SourcePath.clear();
                environment.Enabled = false;
                m_EnvironmentStatus.clear();
            }
        }

        ImGui::BeginDisabled(!environment.Asset);
        ImGui::Checkbox("Enable HDR IBL", &environment.Enabled);
        ImGui::SetNextItemWidth(180.0F);
        ImGui::SliderFloat("Environment Rotation", &environment.RotationDegrees, -180.0F, 180.0F, "%.0f deg",
            ImGuiSliderFlags_AlwaysClamp);
        ImGui::EndDisabled();

        if (environment.Asset)
        {
            const auto utf8 = environment.SourcePath.generic_u8string();
            const std::string label(utf8.begin(), utf8.end());
            ImGui::TextWrapped("Active HDR: %s", label.c_str());
        }
        if (!m_EnvironmentStatus.empty())
            ImGui::TextWrapped("%s", m_EnvironmentStatus.c_str());
    }

    void DrawEnvironmentControls()
    {
        if (!ImGui::CollapsingHeader("Environment"))
            return;

        auto& environment = m_Scene.Environment();
        int source = environment.UseProceduralSky ? 1 : 0;
        ImGui::SetNextItemWidth(180.0F);
        if (ImGui::Combo("Sky Source", &source, "HDR Panorama\0Procedural Sky\0"))
            environment.UseProceduralSky = source == 1;
        ImGui::Checkbox("Show Sky", &environment.ShowSkybox);
        ImGui::SetNextItemWidth(180.0F);
        ImGui::SliderFloat("Environment Intensity", &environment.Intensity, 0.0F, 8.0F, "%.2f",
            ImGuiSliderFlags_AlwaysClamp);

        if (environment.UseProceduralSky)
            DrawSunControls();
        else
            DrawHDREnvironmentControls(environment);

        auto& fog = environment.Fog;
        ImGui::Spacing();
        ImGui::Checkbox("Height Fog", &fog.Enabled);
        if (fog.Enabled)
        {
            if (environment.UseProceduralSky)
                ImGui::Checkbox("Match Sky Horizon", &fog.MatchProceduralSky);
            if (!environment.UseProceduralSky || !fog.MatchProceduralSky)
                ImGui::ColorEdit3("Fog Color", glm::value_ptr(fog.Color), ImGuiColorEditFlags_Float);
            ImGui::SetNextItemWidth(180.0F);
            ImGui::SliderFloat("Fog Density", &fog.Density, 0.0F, 0.30F, "%.3f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SetNextItemWidth(180.0F);
            ImGui::SliderFloat("Fog Start Distance", &fog.StartDistance, 0.0F, 100.0F, "%.1f",
                ImGuiSliderFlags_AlwaysClamp);
            ImGui::SetNextItemWidth(180.0F);
            ImGui::SliderFloat("Fog Base Height", &fog.BaseHeight, -50.0F, 50.0F, "%.1f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::SetNextItemWidth(180.0F);
            ImGui::SliderFloat("Fog Height Falloff", &fog.HeightFalloff, 0.0F, 2.0F, "%.2f",
                ImGuiSliderFlags_AlwaysClamp);
        }
        ImGui::Separator();
    }

    void DrawContentBrowser()
    {
        if (ImGui::Begin(Sandbox::EditorDockspace::ContentBrowser))
        {
            ImGui::BeginDisabled(m_Runtime.ActiveScene() != nullptr);
            DrawEnvironmentControls();
            if (ImGui::Button("Refresh"))
                RefreshAssetFiles();

            ImGui::SameLine();
            ImGui::BeginDisabled(m_SelectedModelFile.empty());
            if (ImGui::Button("Add to Scene"))
            {
                try
                {
                    auto asset = FindOrLoadModel(m_SelectedModelFile);
                    const auto stem = m_SelectedModelFile.stem().u8string();
                    std::string name(stem.begin(), stem.end());

                    // 资源加载完成后才创建实体，并让 Inspector 选中新实体。
                    m_SelectedEntity = m_Scene.CreateEntity(
                        std::move(name), MyEngine::TransformComponent{}, std::move(asset));
                    m_ContentBrowserStatus = "Model added to scene";
                }
                catch (const std::exception& error)
                {
                    m_ContentBrowserStatus = error.what();
                }
            }
            ImGui::EndDisabled();

            ImGui::SameLine();
            ImGui::BeginDisabled(m_SelectedModelFile.empty());
            if (ImGui::Button("Preview Animation"))
            {
                try
                {
                    auto model = FindOrLoadModel(m_SelectedModelFile);
                    if (model->Clips().empty())
                        m_ContentBrowserStatus = "This model has no animation clips.";
                    else
                    {
                        m_AnimationPreview.Open(std::move(model));
                        m_ContentBrowserStatus.clear();
                    }
                }
                catch (const std::exception& error)
                {
                    m_ContentBrowserStatus = error.what();
                }
            }
            ImGui::EndDisabled();

            if (!m_ContentBrowserStatus.empty())
                ImGui::TextWrapped("%s", m_ContentBrowserStatus.c_str());

            ImGui::Separator();
            if (m_ModelFiles.empty())
                ImGui::TextUnformatted("No model files found in assets.");

            for (const auto& path : m_ModelFiles)
            {
                const auto displayPath = path.generic_u8string();
                const std::string label(displayPath.begin(), displayPath.end());
                if (ImGui::Selectable(label.c_str(), path == m_SelectedModelFile))
                    m_SelectedModelFile = path;
            }
            ImGui::EndDisabled();
        }
        ImGui::End();
    }

    void EnsurePlayerSpawn(MyEngine::Scene& scene)
    {
        if (!m_PlayerModel)
        {
            m_PlayerModel = FindOrLoadModel("assets/models/kaykit-knight/knight.gltf");
            const auto& clips = m_PlayerModel->Clips();
            const auto idle = std::find_if(clips.begin(), clips.end(), [](const auto& clip) {
                return clip.Name == "Idle";
            });
            if (idle == clips.end())
                throw std::runtime_error("The Knight model is missing its Idle clip.");
            m_PlayerIdlePose = MyEngine::EvaluatePose(*m_PlayerModel, &*idle, 0.0);
        }
        if (const auto* spawn = scene.PlayerSpawn())
        {
            // 加载场景时保留出生变换和材质覆盖，共用同一份默认骑士资源。
            if (auto* model = scene.FindModel(spawn->ID); model && model->Asset->SourcePath() == m_PlayerModel->SourcePath())
                model->Asset = m_PlayerModel;
            return;
        }
        MyEngine::TransformComponent transform;
        transform.Position = m_PlayerSettings.SpawnFeet;
        transform.RotationDegrees.y = 180.0F; // 骑士资产面朝 +Z，引擎角色正向采用 -Z。
        transform.Scale = glm::vec3(m_PlayerSettings.Height / 2.34F);
        const auto id = scene.CreateEntity("Player Start", transform, m_PlayerModel);
        if (!scene.SetPlayerSpawn(id))
            throw std::runtime_error("Could not designate the player spawn entity.");
        auto ground = MyEngine::MakePlayerGroundMachine(*m_PlayerModel);
        if (!scene.SetAnimator(id, MyEngine::AnimatorComponent{.StateMachine = std::move(ground)}))
            throw std::runtime_error("Could not configure the default player ground animations.");
    }

    void DrawSceneFileControls()
    {
        if (ImGui::Button("Save Scene"))
        {
            try
            {
                MyEngine::SceneSerializer::Save(m_Scene, m_SceneFile);
                m_SceneFileStatus = "Saved Sandbox.scene";
            }
            catch (const std::exception& error)
            {
                m_SceneFileStatus = error.what();
            }
        }

        ImGui::SameLine();
        if (ImGui::Button("Load Scene"))
        {
            try
            {
                auto loaded = MyEngine::SceneSerializer::Load(m_SceneFile);
                auto& environment = loaded.Environment();
                if (!environment.SourcePath.empty())
                {
                    // 同路径可直接共享已生成的只读纹理。不同路径先生成再替换场景。
                    const auto& previous = m_Scene.Environment();
                    environment.Asset = previous.Asset && previous.SourcePath == environment.SourcePath
                        ? previous.Asset : m_SceneRenderer->LoadEnvironment(environment.SourcePath);
                }
                EnsurePlayerSpawn(loaded); // v17 及更老的场景没有出生点标记。
                m_Scene = std::move(loaded);
                m_PendingProbeBake = 0;
                m_ProbeStatus.clear();
                m_AnimatorInspector.Reset();
                m_EnvironmentStatus.clear();

                // 旧场景的选择、拖动和本帧拾取编号都不能用于新场景。
                m_SelectedEntity = 0;
                m_TerrainDraftEntity = 0;
                m_TranslationDrag = {};
                m_LastRenderResult = {};
                m_PreviewPrimaryCamera = false;
                m_SceneFileStatus = "Loaded Sandbox.scene";
            }
            catch (const std::exception& error)
            {
                m_SceneFileStatus = error.what();
            }
        }

        if (!m_SceneFileStatus.empty())
            ImGui::TextWrapped("%s", m_SceneFileStatus.c_str());
        ImGui::Separator();
    }

    void AddPhysicsDemo()
    {
        auto cube = FindOrLoadModel("assets/models/cube/cube.obj");
        MyEngine::TransformComponent floor;
        floor.Position = glm::vec3(0.0F, -0.1F, 0.0F);
        floor.Scale = glm::vec3(10.0F, 0.2F, 10.0F);
        const auto floorID = m_Scene.CreateEntity("Physics Floor", floor, cube);
        m_Scene.SetBoxPhysics(floorID, MyEngine::BoxPhysicsComponent{});

        MyEngine::TransformComponent falling;
        falling.Position.y = 3.0F;
        m_SelectedEntity = m_Scene.CreateEntity("Falling Cube", falling, cube);
        MyEngine::BoxPhysicsComponent dynamic;
        dynamic.Body.Type = MyEngine::RigidBodyType::Dynamic;
        m_Scene.SetBoxPhysics(m_SelectedEntity, dynamic);

        if (!m_Scene.PrimaryCamera())
        {
            MyEngine::TransformComponent camera;
            camera.Position = glm::vec3(0.0F, 2.0F, 9.0F);
            camera.RotationDegrees.x = -8.0F;
            const auto cameraID = m_Scene.CreateEntity(
                "Physics Camera", camera, nullptr, MyEngine::CameraComponent{});
            m_Scene.SetPrimaryCamera(cameraID);
        }
    }

    void DrawSceneHierarchy()
    {
        if (ImGui::Begin(Sandbox::EditorDockspace::Hierarchy))
        {
            ImGui::BeginDisabled(m_Runtime.ActiveScene() != nullptr);
            DrawSceneFileControls();
            DrawLightButtons();
            if (ImGui::Button("Add Terrain"))
                AddTerrain();
            if (ImGui::Button("Add Physics Demo"))
            {
                try
                {
                    AddPhysicsDemo();
                    m_SceneFileStatus.clear();
                }
                catch (const std::exception& error)
                {
                    m_SceneFileStatus = error.what();
                }
            }
            if (ImGui::Button("Add Camera"))
            {
                MyEngine::TransformComponent transform;
                transform.Position = glm::vec3(0.0F, 0.6F, 8.0F);
                m_SelectedEntity = m_Scene.CreateEntity(
                    "Camera", transform, nullptr, MyEngine::CameraComponent{});
                if (!m_Scene.PrimaryCamera())
                    m_Scene.SetPrimaryCamera(m_SelectedEntity);
            }
            if (ImGui::Button("Add Reflection Probe"))
            {
                const auto camera = m_EditorCamera.BuildRenderCamera(1.0F);
                const auto forward = glm::transpose(glm::mat3(camera.View)) * glm::vec3(0, 0, -1);
                m_SelectedEntity = m_Scene.CreateEntity("Reflection Probe",
                    {.Position = camera.Position + forward * 4.0F});
                m_Scene.SetReflectionProbe(m_SelectedEntity, MyEngine::ReflectionProbeComponent{});
            }

            // 增删放在遍历之前，避免修改场景容器时使遍历中的引用失效。
            if (ImGui::Button("Add Backpack"))
            {
                MyEngine::TransformComponent transform;
                transform.Scale = glm::vec3(0.65F);

                m_SelectedEntity = m_Scene.CreateEntity(
                    "New Backpack", transform, FindOrLoadModel(m_BackpackAsset->SourcePath()));
            }

            ImGui::SameLine();

            const auto* spawn = m_Scene.PlayerSpawn();
            ImGui::BeginDisabled(m_SelectedEntity == 0 || (spawn && spawn->ID == m_SelectedEntity));
            if (ImGui::Button("Delete Selected"))
            {
                m_Scene.DestroyEntity(m_SelectedEntity);
                m_SelectedEntity = 0;
            }
            ImGui::EndDisabled();

            ImGui::Separator();
            const auto& entities = m_Scene.Entities();
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(entities.size()));
            while (clipper.Step())
            {
                for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
                {
                    const auto& entity = entities[static_cast<std::size_t>(row)];
                    // 多个实体可以同名，ImGui 用实体 ID 区分各行控件。
                    const std::string uiID = std::to_string(entity.ID);
                    ImGui::PushID(uiID.c_str());
                    if (ImGui::Selectable(entity.Name.c_str(), entity.ID == m_SelectedEntity))
                        m_SelectedEntity = entity.ID;
                    ImGui::PopID();
                }
            }
            ImGui::EndDisabled();
        }

        ImGui::End();
    }

    void DrawBoxPhysicsInspector()
    {
        ImGui::Separator();
        ImGui::TextUnformatted("Box Physics");
        if (auto* physics = m_Scene.FindBoxPhysics(m_SelectedEntity))
        {
            auto edited = *physics;
            int type = edited.Body.Type == MyEngine::RigidBodyType::Dynamic ? 1 : 0;
            bool changed = ImGui::Combo("Body Type", &type, "Static\0Dynamic\0");
            edited.Body.Type = type == 1
                ? MyEngine::RigidBodyType::Dynamic : MyEngine::RigidBodyType::Static;
            changed |= ImGui::SliderFloat("Friction", &edited.Body.Friction, 0.0F, 1.0F);
            changed |= ImGui::SliderFloat("Restitution", &edited.Body.Restitution, 0.0F, 1.0F);
            if (edited.Body.Type == MyEngine::RigidBodyType::Dynamic)
            {
                changed |= ImGui::DragFloat("Mass (kg)", &edited.Body.MassKg, 0.25F, 0.0F, 100000.0F,
                    "%.2f", ImGuiSliderFlags_AlwaysClamp);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("0 uses mass calculated from the collider's volume.");
            }
            changed |= ImGui::DragFloat3(
                "Half Extents", glm::value_ptr(edited.Collider.HalfExtents), 0.05F);
            changed |= ImGui::DragFloat3(
                "Collider Offset", glm::value_ptr(edited.Collider.Offset), 0.05F);
            if (changed && edited.IsValid())
                *physics = edited;

            if (ImGui::Button("Remove Box Physics"))
                m_Scene.SetBoxPhysics(m_SelectedEntity, std::nullopt);
        }
        else if (ImGui::Button("Add Box Physics"))
        {
            MyEngine::BoxPhysicsComponent newPhysics;
            const auto& entities = m_Scene.Entities();
            const auto selected = std::find_if(entities.begin(), entities.end(),
                [this](const auto& entity) { return entity.ID == m_SelectedEntity; });
            if (selected != entities.end() && selected->RenderModel.Asset)
            {
                const auto& model = *selected->RenderModel.Asset;
                const auto& min = model.BoundsMin();
                const auto& max = model.BoundsMax();
                // 盒中心随模型原点偏移，平面模型也保留最小碰撞厚度。
                newPhysics.Collider.Offset = min * 0.5F + max * 0.5F;
                newPhysics.Collider.HalfExtents = glm::max(
                    max * 0.5F - min * 0.5F, glm::vec3(0.01F));
            }
            m_Scene.SetBoxPhysics(m_SelectedEntity, newPhysics);
        }
    }

    void DrawTextureSlot(const char* label, std::shared_ptr<const MyEngine::Texture2D>& overrideMap,
        const std::shared_ptr<const MyEngine::Texture2D>& defaultMap)
    {
        ImGui::PushID(label);
        ImGui::TextUnformatted(label);
        const auto currentName = overrideMap ? overrideMap->SourcePath().filename().u8string() : u8"Model default";
        const std::string preview(currentName.begin(), currentName.end());
        ImGui::SetNextItemWidth(-1.0F);
        if (ImGui::BeginCombo("##Texture", preview.c_str()))
        {
            if (ImGui::Selectable("Model default", !overrideMap))
            {
                overrideMap.reset();
                m_MaterialStatus.clear();
            }
            for (const auto& path : m_TextureFiles)
            {
                const auto utf8 = path.generic_u8string();
                const std::string name(utf8.begin(), utf8.end());
                if (ImGui::Selectable(name.c_str(), overrideMap && overrideMap->SourcePath() == path))
                {
                    try
                    {
                        auto texture = m_MaterialTextures[path].lock();
                        if (!texture)
                            texture = std::make_shared<MyEngine::Texture2D>(path);
                        m_MaterialTextures[path] = texture;
                        // 解码和上传成功后才替换，选到坏文件仍保留当前材质。
                        overrideMap = std::move(texture);
                        m_MaterialStatus.clear();
                    }
                    catch (const std::exception& error)
                    {
                        m_MaterialStatus = error.what();
                    }
                }
            }
            ImGui::EndCombo();
        }

        const auto& displayed = overrideMap ? overrideMap : defaultMap;
        if (displayed)
        {
            const float width = static_cast<float>(displayed->Width());
            const float height = static_cast<float>(displayed->Height());
            const float scale = 56.0F / std::max(width, height);
            ImGui::Image(reinterpret_cast<ImTextureID>(static_cast<std::uintptr_t>(displayed->RendererID())),
                ImVec2(width * scale, height * scale));
        }
        ImGui::PopID();
    }

    void DrawMaterialInspector(MyEngine::ModelComponent& model)
    {
        if (!ImGui::CollapsingHeader("Material", ImGuiTreeNodeFlags_DefaultOpen))
            return;

        auto& overrides = model.Overrides;
        if (ImGui::Button("Reset to Default"))
        {
            overrides = {};
            m_MaterialStatus.clear();
        }
        const auto& materials = model.Asset->Materials();
        bool overrideShading = overrides.Shading.has_value();
        if (ImGui::Checkbox("Override Shading Model", &overrideShading))
        {
            if (overrideShading)
                overrides.Shading = materials.front().Shading;
            else
                overrides.Shading.reset();
        }
        if (overrides.Shading)
        {
            int mode = static_cast<int>(*overrides.Shading);
            if (ImGui::Combo("Shading Model", &mode, "Phong\0PBR\0"))
                overrides.Shading = static_cast<MyEngine::ShadingModel>(mode);
        }
        // 无实体覆盖时，各子网格仍可分别使用自己的着色模型。
        bool usesPBR = false;
        bool usesPhong = false;
        for (const auto& material : materials)
        {
            const auto shading = overrides.Shading.value_or(material.Shading);
            usesPBR |= shading == MyEngine::ShadingModel::PBR;
            usesPhong |= shading == MyEngine::ShadingModel::Phong;
        }
        if (!overrides.Shading)
            ImGui::TextUnformatted(usesPBR && usesPhong ? "Default: Mixed (per material slot)" :
                usesPBR ? "Default: PBR" : "Default: Phong");
        const auto sharedDefaultMap = [&](auto slot) -> std::shared_ptr<const MyEngine::Texture2D> {
            const auto& first = materials.front().*slot;
            for (const auto& material : materials)
                if (material.*slot != first)
                    return nullptr;
            return first;
        };
        DrawTextureSlot(usesPBR ? "Base Color / Diffuse Map" : "Diffuse Map",
            overrides.DiffuseMap, sharedDefaultMap(&MyEngine::Material::DiffuseMap));
        if (usesPhong)
            DrawTextureSlot("Specular Map", overrides.SpecularMap, sharedDefaultMap(&MyEngine::Material::SpecularMap));
        if (usesPBR)
            DrawTextureSlot("Normal Map", overrides.NormalMap, sharedDefaultMap(&MyEngine::Material::NormalMap));

        bool overrideTint = overrides.DiffuseTint.has_value();
        if (ImGui::Checkbox("Override Tint", &overrideTint))
        {
            if (overrideTint)
                overrides.DiffuseTint = glm::vec3(1.0F);
            else
                overrides.DiffuseTint.reset();
        }
        if (overrides.DiffuseTint)
            ImGui::ColorEdit3("Tint", glm::value_ptr(*overrides.DiffuseTint));

        if (usesPhong)
        {
            bool overrideShininess = overrides.Shininess.has_value();
            if (ImGui::Checkbox("Override Shininess", &overrideShininess))
            {
                if (overrideShininess)
                    overrides.Shininess = MyEngine::Material::DefaultShininess;
                else
                    overrides.Shininess.reset();
            }
            if (overrides.Shininess)
                ImGui::SliderFloat("Shininess", &*overrides.Shininess, 1.0F, MyEngine::Material::MaxShininess,
                    "%.1f", ImGuiSliderFlags_AlwaysClamp);
        }
        if (usesPBR)
        {
            // 勾选后覆盖整个实体；取消后恢复各材质槽自己的默认值。
            const auto drawFactor = [](const char* checkbox, const char* label,
                std::optional<float>& value, float initial) {
                bool enabled = value.has_value();
                if (ImGui::Checkbox(checkbox, &enabled))
                {
                    if (enabled) value = initial;
                    else value.reset();
                }
                if (value)
                    ImGui::SliderFloat(label, &*value, 0.0F, 1.0F, "%.3f", ImGuiSliderFlags_AlwaysClamp);
            };
            drawFactor("Override Metallic", "Metallic", overrides.Metallic, materials.front().Metallic);
            drawFactor("Override Roughness", "Roughness", overrides.Roughness, materials.front().Roughness);
            ImGui::TextWrapped("Direct-light PBR. Environment reflections (IBL) are not available yet.");
        }
        if (!m_MaterialStatus.empty())
            ImGui::TextWrapped("%s", m_MaterialStatus.c_str());
    }

    void DrawLightButtons()
    {
        using MyEngine::LightType;
        const auto add = [&](const char* label, LightType type, std::size_t limit) {
            const auto& entities = m_Scene.Entities();
            const auto count = std::count_if(entities.begin(), entities.end(), [type](const auto& entity) {
                return entity.Light && entity.Light->Type == type;
            });
            ImGui::BeginDisabled(static_cast<std::size_t>(count) >= limit);
            if (ImGui::Button(label))
            {
                auto preset = Sandbox::CreateEditorLightPreset(type);
                m_SelectedEntity = m_Scene.CreateEntity(
                    type == LightType::Directional ? "Directional Light" :
                    type == LightType::Spot ? "Spot Light" : "Point Light", preset.Pose);
                m_Scene.SetLight(m_SelectedEntity, preset.Light);
            }
            ImGui::EndDisabled();
        };
        add("Add Directional Light", LightType::Directional, MyEngine::RenderSnapshot::MaxDirectionalLights);
        add("Add Point Light", LightType::Point, MyEngine::RenderSnapshot::MaxPointLights);
        add("Add Spot Light", LightType::Spot, MyEngine::RenderSnapshot::MaxSpotLights);
    }

    void DrawLightInspector(MyEngine::LightComponent& light)
    {
        ImGui::Separator();
        ImGui::TextUnformatted(light.Type == MyEngine::LightType::Directional ? "Directional Light" :
            light.Type == MyEngine::LightType::Spot ? "Spot Light" : "Point Light");
        auto edited = light;
        ImGui::Checkbox("Enabled", &edited.Enabled);
        ImGui::Checkbox("Solo Selected Light", &m_SoloSelectedLight);
        if (m_SoloSelectedLight)
            ImGui::TextWrapped("Editor preview: only this light, with low ambient. Play uses all lights.");
        ImGui::ColorEdit3("Light Color", glm::value_ptr(edited.Color));
        ImGui::DragFloat("Intensity", &edited.Intensity, 0.05F, 0.0F, MyEngine::LightComponent::MaxIntensity,
            "%.2f", ImGuiSliderFlags_AlwaysClamp);
        if (edited.Type != MyEngine::LightType::Directional)
        {
            ImGui::DragFloat("Range", &edited.Range, 0.05F, 0.01F, 10000.0F, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            if (edited.Type == MyEngine::LightType::Spot)
            {
                ImGui::TextWrapped("Rotate the entity to aim along local -Z. Angles are half angles.");
                ImGui::SliderFloat("Inner Angle", &edited.InnerAngleDegrees, 0.0F,
                    edited.OuterAngleDegrees - 0.1F, "%.1f", ImGuiSliderFlags_AlwaysClamp);
                ImGui::SliderFloat("Outer Angle", &edited.OuterAngleDegrees,
                    edited.InnerAngleDegrees + 0.1F, std::max(88.0F, edited.OuterAngleDegrees),
                    "%.1f", ImGuiSliderFlags_AlwaysClamp);
            }
            auto& shadow = edited.LocalShadows;
            ImGui::Checkbox("Cast Shadows", &shadow.Enabled);
            if (!shadow.Enabled) ImGui::TextWrapped("Shadows are disabled for this light.");
            if (shadow.Enabled)
            {
                if (ImGui::Button("Reset Shadow Bias"))
                {
                    const auto defaults = Sandbox::CreateEditorLightPreset(edited.Type).Light.LocalShadows;
                    shadow.MinBias = defaults.MinBias;
                    shadow.SlopeBias = defaults.SlopeBias;
                }
                ImGui::TextWrapped(edited.Type == MyEngine::LightType::Point ?
                    "Each enabled point light casts shadows (1024 per face)." :
                    "Each enabled spot light casts shadows (2048).");
                shadow.NearClip = std::min(shadow.NearClip, edited.Range * 0.5F);
                ImGui::DragFloat("Shadow Near", &shadow.NearClip, 0.001F, 0.001F, edited.Range * 0.99F,
                    "%.3f", ImGuiSliderFlags_AlwaysClamp);
                ImGui::DragFloat("Shadow Min Bias", &shadow.MinBias, 0.0001F, 0.0F, 0.1F,
                    "%.5f", ImGuiSliderFlags_AlwaysClamp);
                ImGui::DragFloat("Shadow Slope Bias", &shadow.SlopeBias, 0.0001F, 0.0F, 0.1F,
                    "%.5f", ImGuiSliderFlags_AlwaysClamp);
            }
        }
        else
        {
            ImGui::TextWrapped("Rotate the entity to aim the light.");
            auto& shadow = edited.Shadows;
            ImGui::Checkbox("Cast Shadows", &shadow.Enabled);
            if (shadow.Enabled)
            {
                ImGui::TextWrapped("Each enabled directional light casts shadows (2048).");
                ImGui::Checkbox("Use CSM (4 cascades)", &shadow.UseCSM);
                if (shadow.UseCSM)
                {
                    ImGui::DragFloat("Shadow Distance", &shadow.ShadowDistance, 1, 1, 10000, "%.1f", ImGuiSliderFlags_AlwaysClamp);
                    ImGui::SliderFloat("Split Lambda", &shadow.SplitLambda, 0, 1);
                    ImGui::SliderFloat("Cascade Blend", &shadow.CascadeBlendRatio, 0, 0.3F);
                    ImGui::SliderFloat("Distance Fade", &shadow.DistanceFadeRatio, 0, 0.5F);
                    ImGui::DragFloat("Caster Depth Padding", &shadow.DepthPadding, 0.1F, 0.1F, 1000, "%.1f", ImGuiSliderFlags_AlwaysClamp);
                    ImGui::SliderFloat("CSM Bias (texels)", &shadow.TexelBias, 0, 10);
                    ImGui::SliderFloat("CSM Slope Bias", &shadow.SlopeTexelBias, 0, 10);
                    ImGui::SliderFloat("Max CSM Softness", &shadow.MaxSoftnessWorld, 0, 5, "%.3f world units");
                    ImGui::Checkbox("Debug Cascades", &m_DebugCascades);
                    ImGui::TextWrapped("Cascades follow the active view camera. Fixed center and extent are used only when CSM is off.");
                }
                else
                {
                    ImGui::DragFloat3("Shadow Center", glm::value_ptr(shadow.Center), 0.1F);
                    ImGui::DragFloat("Shadow Half Extent", &shadow.HalfExtent, 0.1F, 0.1F, 10000.0F,
                        "%.2f", ImGuiSliderFlags_AlwaysClamp);
                    ImGui::DragFloat("Shadow Distance", &shadow.Distance, 0.1F, 0.1F, 10000.0F,
                        "%.2f", ImGuiSliderFlags_AlwaysClamp);
                    ImGui::DragFloat("Shadow Near", &shadow.NearClip, 0.01F, 0.001F, shadow.FarClip - 0.001F,
                        "%.3f", ImGuiSliderFlags_AlwaysClamp);
                    ImGui::DragFloat("Shadow Far", &shadow.FarClip, 0.1F, shadow.NearClip + 0.001F, 20000.0F,
                        "%.2f", ImGuiSliderFlags_AlwaysClamp);
                }
                if (!shadow.UseCSM)
                {
                    ImGui::DragFloat("Shadow Min Bias", &shadow.MinBias, 0.0001F, 0.0F, 0.1F,
                        "%.5f", ImGuiSliderFlags_AlwaysClamp);
                    ImGui::DragFloat("Shadow Slope Bias", &shadow.SlopeBias, 0.0001F, 0.0F, 0.1F,
                        "%.5f", ImGuiSliderFlags_AlwaysClamp);
                }
            }
        }
        const bool castsShadow = edited.Type == MyEngine::LightType::Directional ?
            edited.Shadows.Enabled : edited.LocalShadows.Enabled;
        if (castsShadow)
        {
            auto& filter = edited.Type == MyEngine::LightType::Directional ?
                edited.Shadows.Filter : edited.LocalShadows.Filter;
            ImGui::Separator();
            int mode = !filter.Enabled ? 0 : filter.Mode == MyEngine::ShadowFilterMode::PCF ? 1 : 2;
            if (ImGui::Combo("Shadow Filtering", &mode, "Hard\0PCF\0PCSS\0"))
            {
                filter.Enabled = mode != 0;
                filter.Mode = mode == 2 ? MyEngine::ShadowFilterMode::PCSS : MyEngine::ShadowFilterMode::PCF;
            }
            if (filter.Enabled)
            {
                int quality = static_cast<int>(filter.Quality);
                if (ImGui::Combo("Shadow Quality", &quality, "Low\0Medium\0High\0"))
                    filter.Quality = static_cast<MyEngine::ShadowFilterQuality>(quality);
                if (filter.Mode == MyEngine::ShadowFilterMode::PCSS)
                {
                    if (edited.Type == MyEngine::LightType::Directional)
                        ImGui::DragFloat("Source Angular Radius", &filter.AngularRadiusDegrees, 0.01F, 0, 10,
                            "%.3f deg", ImGuiSliderFlags_AlwaysClamp);
                    else
                        ImGui::DragFloat("Source Radius", &filter.SourceRadius, 0.01F, 0, 10,
                            "%.3f", ImGuiSliderFlags_AlwaysClamp);
                    if (edited.Type == MyEngine::LightType::Directional && edited.Shadows.UseCSM)
                        ImGui::TextWrapped("CSM uses Max CSM Softness in world units across all cascades.");
                    else
                    ImGui::SliderFloat("Max PCSS Radius", &filter.MaxRadius, 1, 64, "%.1f texels", ImGuiSliderFlags_AlwaysClamp);
                    ImGui::SliderFloat("Blocker Search Limit", &filter.SearchRadius, 1, 128, "%.1f texels", ImGuiSliderFlags_AlwaysClamp);
                    const int search[] = {8,16,32}, samples[] = {16,32,64};
                    ImGui::Text("Max samples: %d search + %d filter", search[quality], samples[quality]);
                    ImGui::TextWrapped("Source size 0 uses hard shadows. Contact shadows sharpen automatically; greater separation softens edges.");
                }
                else
                {
                    ImGui::SliderFloat("PCF Radius", &filter.Radius, 0, 8, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                    const int samples2D[] = {4,9,25}, samplesPoint[] = {8,20,32};
                    ImGui::Text("Depth comparisons: %d", filter.Radius == 0 ? 1 :
                        edited.Type == MyEngine::LightType::Point ? samplesPoint[quality] : samples2D[quality]);
                    ImGui::TextWrapped("Radius 0 uses a hard shadow. Larger radius softens edges.");
                }
            }
        }
        if (edited.IsValid())
            light = edited;
    }

    void AddTerrain()
    {
        MyEngine::TransformComponent pose;
        pose.Position.y = -2.5F;
        const auto id = m_Scene.CreateEntity("Terrain", pose);
        try
        {
            if (!m_Scene.SetTerrain(id, MyEngine::TerrainSettings{}))
                throw std::runtime_error("Could not create terrain");

            const auto& asset = *m_Scene.FindModel(id)->Asset;
            const glm::vec3 center = (asset.BoundsMin() + asset.BoundsMax()) * 0.5F;
            m_Scene.FindTransform(id)->Position = {-center.x, pose.Position.y, -center.z};
            m_SelectedEntity = id;
            m_SceneFileStatus.clear();
        }
        catch (const std::exception& error)
        {
            m_Scene.DestroyEntity(id);
            m_SceneFileStatus = error.what();
        }
    }

    void DrawTerrainInspector(const MyEngine::TerrainSettings& terrain)
    {
        if (m_TerrainDraftEntity != m_SelectedEntity)
        {
            m_TerrainDraftEntity = m_SelectedEntity;
            m_TerrainDraft = terrain;
            m_TerrainStatus.clear();
        }
        if (!ImGui::CollapsingHeader("Terrain", ImGuiTreeNodeFlags_DefaultOpen))
            return;

        const auto source = m_TerrainDraft.Heightmap.filename().u8string();
        const std::string preview = source.empty() ? "Demo hills" : std::string(source.begin(), source.end());
        if (ImGui::BeginCombo("Heightmap", preview.c_str()))
        {
            if (ImGui::Selectable("Demo hills", m_TerrainDraft.Heightmap.empty()))
                m_TerrainDraft.Heightmap.clear();
            for (const auto& path : m_TextureFiles)
            {
                const auto utf8 = path.generic_u8string();
                const std::string name(utf8.begin(), utf8.end());
                if (ImGui::Selectable(name.c_str(), path == m_TerrainDraft.Heightmap))
                    m_TerrainDraft.Heightmap = path;
            }
            ImGui::EndCombo();
        }
        ImGui::DragFloat("Cell Size", &m_TerrainDraft.CellSize, 0.01F, 0.01F, 100.0F,
            "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::DragFloat("Height Scale", &m_TerrainDraft.HeightScale, 0.05F, 0.0F, 1000.0F,
            "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::DragFloat("Meters Per Tile", &m_TerrainDraft.MetersPerTile, 0.05F, 0.01F, 1000.0F,
            "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::Checkbox("Enable Collision", &m_TerrainDraft.EnableCollision);
        if (ImGui::Button("Apply Terrain"))
        {
            try
            {
                if (!m_Scene.SetTerrain(m_SelectedEntity, m_TerrainDraft))
                    throw std::runtime_error("Invalid terrain settings");
                m_TerrainStatus = "Terrain rebuilt";
            }
            catch (const std::exception& error)
            {
                m_TerrainStatus = error.what();
            }
        }
        if (!m_TerrainStatus.empty())
            ImGui::TextWrapped("%s", m_TerrainStatus.c_str());
    }


    void BakePendingReflectionProbe()
    {
        const auto id = std::exchange(m_PendingProbeBake, 0);
        if (!id || m_Runtime.ActiveScene()) return;
        auto* probe = m_Scene.FindReflectionProbe(id);
        const auto* transform = m_Scene.FindTransform(id);
        if (!probe || !transform) return;
        m_ProbeStatusEntity = id;
        try
        {
            // 烘焙正在编辑的场景，完成六面渲染与预过滤后才交换纹理。
            auto asset = m_SceneRenderer->BakeReflectionProbe(m_Scene, transform->Position, probe->CaptureFar, id);
            probe->BakedPosition = transform->Position;
            probe->BakedFar = probe->CaptureFar;
            probe->BakedAsset = std::move(asset);
            m_ProbeStatus.clear();
        }
        catch (const std::exception& error)
        {
            m_ProbeStatus = error.what();
        }
    }

    void DrawReflectionProbeInspector(const MyEngine::TransformComponent& transform)
    {
        ImGui::Separator();
        auto* probe = m_Scene.FindReflectionProbe(m_SelectedEntity);
        if (!probe)
        {
            if (ImGui::Button("Add Reflection Probe Component"))
                m_Scene.SetReflectionProbe(m_SelectedEntity, MyEngine::ReflectionProbeComponent{});
            return;
        }

        ImGui::TextUnformatted("Reflection Probe");
        auto edited = *probe;
        bool changed = ImGui::Checkbox("Enabled##ReflectionProbe", &edited.Enabled);
        changed |= ImGui::DragFloat("Capture Far##ReflectionProbe", &edited.CaptureFar, 1.0F, 0.2F, 1000.0F);
        changed |= ImGui::DragFloat("Inner Radius##ReflectionProbe", &edited.InnerRadius, 0.1F, 0.0F, 1000.0F);
        changed |= ImGui::DragFloat("Outer Radius##ReflectionProbe", &edited.OuterRadius, 0.1F, 0.1F, 1000.0F);
        if (changed && edited.IsValid()) *probe = std::move(edited);

        ImGui::TextUnformatted(probe->HasBakeAt(transform.Position) ? "Baked (this session)" : "Needs bake");
        if (ImGui::Button("Bake Reflection Probe")) m_PendingProbeBake = m_SelectedEntity;
        ImGui::SameLine();
        if (ImGui::Button("Remove Probe"))
        {
            m_Scene.SetReflectionProbe(m_SelectedEntity, std::nullopt);
            m_ProbeStatus.clear();
        }
        if (m_ProbeStatusEntity == m_SelectedEntity && !m_ProbeStatus.empty())
            ImGui::TextWrapped("%s", m_ProbeStatus.c_str());
    }

    void DrawInspector()
    {
        if (ImGui::Begin(Sandbox::EditorDockspace::Inspector))
        {
            ImGui::BeginDisabled(m_Runtime.ActiveScene() != nullptr);
            // 每帧按选中 ID 找组件，拖动控件直接写回场景，下一帧绘制时生效。
            auto* transform = m_Scene.FindTransform(m_SelectedEntity);

            if (transform)
            {
                ImGui::DragFloat3(
                    "Position", glm::value_ptr(transform->Position), 0.05F);

                ImGui::DragFloat3(
                    "Rotation (deg)",
                    glm::value_ptr(transform->RotationDegrees), 0.5F);

                const auto* spawn = m_Scene.PlayerSpawn();
                const bool isPlayerSpawn = spawn && spawn->ID == m_SelectedEntity;
                if (isPlayerSpawn)
                    ImGui::TextWrapped("Player Start: drag the gizmo or edit Position to set the Play spawn.");

                const auto* terrain = m_Scene.FindTerrain(m_SelectedEntity);
                if (terrain)
                    DrawTerrainInspector(*terrain);

                if (auto* model = m_Scene.FindModel(m_SelectedEntity))
                {
                    if (!model->Asset->Clips().empty() && ImGui::Button("Open Animation Preview"))
                        m_AnimationPreview.Open(model->Asset);
                    m_AnimatorInspector.Draw(m_Scene, m_SelectedEntity, *model->Asset, isPlayerSpawn);
                    DrawMaterialInspector(*model);
                    const auto& weights = m_LastRenderResult.ReflectionWeights;
                    if (weights.Target == m_SelectedEntity)
                    {
                        ImGui::Text("PBR reflection: A %.0f%% | B %.0f%% | Sky %.0f%%",
                            weights.Local[0] * 100, weights.Local[1] * 100, weights.Sky * 100);
                    }
                }

                DrawReflectionProbeInspector(*transform);

                if (auto* light = m_Scene.FindLight(m_SelectedEntity))
                    DrawLightInspector(*light);

                if (auto* camera = m_Scene.FindCamera(m_SelectedEntity))
                {
                    ImGui::Separator();
                    ImGui::TextUnformatted("Camera");

                    // 先编辑副本，避免把非法裁剪范围交给投影矩阵。
                    auto edited = *camera;
                    bool changed = ImGui::DragFloat("FOV (deg)", &edited.FovDegrees, 0.5F);
                    changed |= ImGui::DragFloat("Near Clip", &edited.NearClip, 0.01F);
                    changed |= ImGui::DragFloat("Far Clip", &edited.FarClip, 1.0F);
                    if (changed && edited.IsValid())
                        *camera = edited;

                    const auto* primary = m_Scene.PrimaryCamera();
                    if (primary && primary->ID == m_SelectedEntity)
                        ImGui::TextUnformatted("Primary Camera");
                    else if (ImGui::Button("Set as Primary"))
                        m_Scene.SetPrimaryCamera(m_SelectedEntity);
                }

                if (!isPlayerSpawn)
                {
                    ImGui::Separator();
                    ImGui::TextUnformatted("Native Script");
                    if (auto* script = m_Scene.FindNativeScript(m_SelectedEntity))
                    {
                        ImGui::TextUnformatted("RotateScript");
                        auto edited = *script;
                        if (ImGui::DragFloat("Degrees / Second", &edited.DegreesPerSecond, 1.0F) &&
                            edited.IsValid())
                        {
                            *script = edited;
                        }

                        if (ImGui::Button("Remove Script"))
                            m_Scene.SetNativeScript(m_SelectedEntity, std::nullopt);
                    }
                    else if (ImGui::Button("Add Rotate Script"))
                    {
                        m_Scene.SetNativeScript(
                            m_SelectedEntity, MyEngine::NativeScriptComponent{});
                    }
                    if (!terrain)
                        DrawBoxPhysicsInspector();
                }
            }
            else
            {
                ImGui::TextWrapped("Select an entity in Scene Hierarchy.");
            }
            ImGui::EndDisabled();
            m_AnimatorInspector.DrawRuntime(m_Runtime, m_SelectedEntity);
        }

        ImGui::End();
    }

    bool DrawTranslationGizmo(const ImVec2& imageMin, const ImVec2& imageSize)
    {
        auto* transform = m_Scene.FindTransform(m_SelectedEntity);
        if (!transform || m_MouseLook)
        {
            m_TranslationDrag = {};
            return false;
        }

        const ImVec2 mousePos = ImGui::GetMousePos();
        const glm::vec2 mouse(mousePos.x, mousePos.y);
        const auto toScreen = [&](const glm::vec4& clip) {
            const glm::vec2 ndc = glm::vec2(clip) / clip.w;
            return glm::vec2(
                imageMin.x + (ndc.x + 1.0F) * 0.5F * imageSize.x,
                imageMin.y + (1.0F - ndc.y) * 0.5F * imageSize.y);
        };

        const glm::vec4 originClip =
            m_SceneViewProjection * glm::vec4(transform->Position, 1.0F);
        // 原点在近裁剪面外时，透视除法无法给出可用的手柄位置。
        if (originClip.w <= 0.0F || originClip.z < -originClip.w ||
            originClip.z > originClip.w)
            return m_TranslationDrag.Entity != 0;

        const glm::vec2 origin = toScreen(originClip);
        const float worldLength = originClip.w * 0.16F;
        const ImU32 colors[] = {
            IM_COL32(235, 75, 75, 255),
            IM_COL32(85, 220, 105, 255),
            IM_COL32(80, 150, 255, 255)
        };
        struct AxisHandle
        {
            glm::vec2 End{0.0F};
            float ClipW = 0.0F;
            bool Visible = false;
        };
        AxisHandle handles[3];
        int hoveredAxis = -1;
        float nearestDistanceSquared = 8.0F * 8.0F;
        for (int axis = 0; axis < 3; ++axis)
        {
            glm::vec3 endPosition = transform->Position;
            endPosition[axis] += worldLength;
            const glm::vec4 endClip =
                m_SceneViewProjection * glm::vec4(endPosition, 1.0F);
            if (endClip.w <= 0.0F || endClip.z < -endClip.w ||
                endClip.z > endClip.w)
                continue;

            const glm::vec2 end = toScreen(endClip);
            const glm::vec2 line = end - origin;
            const float lengthSquared = glm::dot(line, line);
            // 几乎正对相机的轴投影太短，转动视角后再操作这根轴。
            if (lengthSquared < 8.0F * 8.0F)
                continue;

            handles[axis] = {end, endClip.w, true};
            // 从轴线外侧开始命中，避免三根轴在原点处争抢鼠标。
            const float along = std::clamp(
                glm::dot(mouse - origin, line) / lengthSquared, 0.35F, 1.0F);
            const glm::vec2 offset = mouse - (origin + along * line);
            const float distanceSquared = glm::dot(offset, offset);
            if (ImGui::IsItemHovered() && distanceSquared < nearestDistanceSquared)
            {
                nearestDistanceSquared = distanceSquared;
                hoveredAxis = axis;
            }
        }

        if (hoveredAxis >= 0 && m_TranslationDrag.Entity == 0 &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        {
            const AxisHandle& handle = handles[hoveredAxis];
            m_TranslationDrag = {m_SelectedEntity, hoveredAxis, transform->Position,
                mouse, handle.End - origin, worldLength, originClip.w, handle.ClipW};
        }

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(imageMin,
            ImVec2(imageMin.x + imageSize.x, imageMin.y + imageSize.y), true);
        for (int axis = 0; axis < 3; ++axis)
        {
            if (!handles[axis].Visible)
                continue;

            const bool active = m_TranslationDrag.Entity != 0
                ? axis == m_TranslationDrag.Axis : axis == hoveredAxis;
            const ImU32 color = active ? IM_COL32(255, 225, 105, 255) : colors[axis];
            const ImVec2 end(handles[axis].End.x, handles[axis].End.y);
            drawList->AddLine(ImVec2(origin.x, origin.y), end, color, active ? 4.0F : 2.5F);
            drawList->AddCircleFilled(end, active ? 6.0F : 4.5F, color);
        }
        drawList->PopClipRect();

        if (m_TranslationDrag.Entity != 0)
        {
            const auto& drag = m_TranslationDrag;
            const float fraction = glm::dot(mouse - drag.StartMouse, drag.ScreenAxis) /
                glm::dot(drag.ScreenAxis, drag.ScreenAxis);
            // 屏幕比例经过透视除法，用两个端点的 clip.w 换算回世界空间比例。
            const float denominator = drag.EndW + fraction * (drag.OriginW - drag.EndW);
            if (denominator > drag.OriginW * 0.01F)
            {
                transform->Position[drag.Axis] = drag.StartPosition[drag.Axis] +
                    drag.WorldLength * fraction * drag.OriginW / denominator;
            }
        }

        return hoveredAxis >= 0 || m_TranslationDrag.Entity != 0;
    }

    void StartPlay()
    {
        try
        {
            EnsurePlayerSpawn(m_Scene);
            m_Runtime.Start(m_Scene,
                [](MyEngine::Scene& scene, MyEngine::EntityID id,
                    const MyEngine::NativeScriptComponent& config) -> std::unique_ptr<MyEngine::NativeScript>
                {
                    switch (config.Type)
                    {
                    case MyEngine::NativeScriptType::Rotate:
                        return std::make_unique<RotateScript>(scene, id, config.DegreesPerSecond);
                    }
                    return nullptr;
                }, m_PlayerSettings, m_PlayerModel,
                MyEngine::PlayerVisualSettings{.YawOffsetDegrees = 180.0F,
                    .RunClip = "Run", .JumpClip = "Jump", .FallClip = "Fall",
                    .LandPrepareClip = "LandPrepare", .LandClip = "Land"});
        }
        catch (const std::exception& error)
        {
            m_RuntimeStatus = error.what();
            return;
        }

        SetMouseLook(false);
        m_Runtime.SetPlayerVisualVisible(m_PlayerThirdPerson);
        auto pose = m_Runtime.ActiveScene()->PrimaryCamera()->Transform;
        pose.Scale = glm::vec3(1.0F);
        const auto direction = glm::normalize(glm::vec3(pose.Matrix() * glm::vec4(0, 0, -1, 0)));
        m_PlayerLook.SetAngles(glm::degrees(std::atan2(direction.z, direction.x)),
            glm::degrees(std::asin(std::clamp(direction.y, -1.0F, 1.0F))));
        m_PreviewPrimaryCamera = false;
        m_TranslationDrag = {};
        m_LastRenderResult = {};
        m_RuntimeStatus.clear();
    }

    void StopPlay()
    {
        SetMouseLook(false);
        m_Runtime.Stop();
        m_TranslationDrag = {};
        m_LastRenderResult = {};
    }

    void DrawBloomControls()
    {
        ImGui::SameLine();
        ImGui::Checkbox("Bloom", &m_Bloom.Enabled);
        ImGui::SameLine();
        if (ImGui::Button("Bloom Settings"))
            ImGui::OpenPopup("##BloomSettings");
        if (ImGui::BeginPopup("##BloomSettings"))
        {
            ImGui::PushItemWidth(180.0F);
            ImGui::SliderFloat("Threshold", &m_Bloom.Threshold, 0.0F, 16.0F, "%.2f",
                ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderFloat("Soft Knee", &m_Bloom.SoftKnee, 0.0F, 1.0F, "%.2f",
                ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderFloat("Intensity", &m_Bloom.Intensity, 0.0F, 2.0F, "%.2f",
                ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderFloat("Radius", &m_Bloom.Radius, 0.5F, 3.0F, "%.2f",
                ImGuiSliderFlags_AlwaysClamp);
            ImGui::PopItemWidth();
            ImGui::EndPopup();
        }
    }

    void DrawSSAOControls()
    {
        ImGui::Checkbox("SSAO", &m_SSAO.Enabled);
        ImGui::SameLine();
        if (ImGui::Button("SSAO Settings"))
            ImGui::OpenPopup("##SSAOSettings");
        if (ImGui::BeginPopup("##SSAOSettings"))
        {
            ImGui::PushItemWidth(180.0F);
            ImGui::SliderFloat("Radius", &m_SSAO.Radius, 0.05F, 3.0F, "%.2f",
                ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderFloat("Bias", &m_SSAO.Bias, 0.0F, 0.10F, "%.3f",
                ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderFloat("Strength", &m_SSAO.Strength, 0.0F, 4.0F, "%.2f",
                ImGuiSliderFlags_AlwaysClamp);
            ImGui::PopItemWidth();
            ImGui::Checkbox("Show AO Preview", &m_ShowSSAOPreview);
            ImGui::EndPopup();
        }
    }

    void DrawMSAAControls()
    {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(82.0F);
        int mode = m_MSAASamples == 4 ? 1 : 0;
        const bool changed = ImGui::Combo("MSAA", &mode, "Off\0" "4x\0");
        if (changed)
            m_MSAASamples = mode == 1 ? 4 : 1;
        if (!changed && m_LastRenderResult.FrameNumber != 0 &&
            m_MSAASamples == 4 && m_LastRenderResult.SceneSamples == 1)
        {
            ImGui::SameLine();
            ImGui::TextDisabled("4x unavailable; using Off");
        }
    }

    void DrawSSAOPreview()
    {
        if (!m_ShowSSAOPreview)
            return;

        ImGui::SetNextWindowSize(ImVec2(480.0F, 310.0F), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("SSAO Preview", &m_ShowSSAOPreview))
        {
            if (m_LastRenderResult.AmbientOcclusionTexture == 0)
                ImGui::TextDisabled("Enable SSAO and set Strength above zero.");
            else
            {
                const auto size = ImGui::GetContentRegionAvail();
                const float aspect = static_cast<float>(m_SceneFramebuffer->Width()) / m_SceneFramebuffer->Height();
                const float width = std::min(size.x, size.y * aspect);
                if (width > 0.0F)
                {
                    const auto texture = reinterpret_cast<ImTextureID>(
                        static_cast<std::uintptr_t>(m_LastRenderResult.AmbientOcclusionTexture));
                    ImGui::Image(texture, ImVec2(width, width / aspect), ImVec2(0, 1), ImVec2(1, 0));
                }
            }
        }
        ImGui::End();
    }

    void DrawSceneViewport()
    {
        auto& window = MyEngine::Application::Get().GetWindow();
        if (!window.IsFocused() || !ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
            m_SelectedEntity != m_TranslationDrag.Entity)
            m_TranslationDrag = {};

        bool viewportVisible = false;
        if (ImGui::Begin(Sandbox::EditorDockspace::Viewport))
        {
            if (m_Runtime.ActiveScene())
            {
                if (ImGui::Button("Stop"))
                    StopPlay();
            }
            else if (ImGui::Button("Play"))
                StartPlay();

            if (!m_Runtime.ActiveScene())
            {
                const bool hasPrimaryCamera = m_Scene.PrimaryCamera() != nullptr;
                if (!hasPrimaryCamera)
                    m_PreviewPrimaryCamera = false;

                ImGui::SameLine();
                ImGui::BeginDisabled(!hasPrimaryCamera);
                if (ImGui::Checkbox("Preview Primary Camera", &m_PreviewPrimaryCamera))
                    m_TranslationDrag = {};
                ImGui::EndDisabled();
            }

            if (m_Runtime.GetPlayerState())
            {
                ImGui::SameLine();
                if (ImGui::Checkbox("Third Person", &m_PlayerThirdPerson))
                    m_Runtime.SetPlayerVisualVisible(m_PlayerThirdPerson);
                ImGui::TextUnformatted("WASD: move | Shift: run | Space: jump | Hold RMB: look");
            }
            if (!m_RuntimeStatus.empty())
                ImGui::TextWrapped("%s", m_RuntimeStatus.c_str());

            ImGui::SetNextItemWidth(150.0F);
            ImGui::SliderFloat("Exposure EV", &m_ExposureEV, -6.0F, 6.0F, "%.1f",
                ImGuiSliderFlags_AlwaysClamp);
            DrawBloomControls();
            DrawSSAOControls();
            DrawMSAAControls();

            // Stop 在绘制之后触发，等视口显示编辑场景再恢复拾取和手柄。
            const bool canEditViewport = !m_Runtime.ActiveScene() && !m_RenderedRuntimeFrame;

            const ImVec2 available = ImGui::GetContentRegionAvail();

            if (available.x > 0.0F && available.y > 0.0F)
            {
                const float aspect = static_cast<float>(m_SceneFramebuffer->Width()) /
                    static_cast<float>(m_SceneFramebuffer->Height());
                // 同时满足面板的宽和高限制，让图像保持原比例。
                const float width = std::min(available.x, available.y * aspect);

                // 把颜色附件的纹理编号交给 ImGui，像素留在 GPU 上。
                const auto textureID = reinterpret_cast<ImTextureID>(
                    static_cast<std::uintptr_t>(m_ViewportFramebuffer->ColorTextureID()));

                const ImVec2 imageSize(width, width / aspect);
                const ImVec2 cursor = ImGui::GetCursorPos();
                ImGui::SetCursorPos(ImVec2(
                    cursor.x + (available.x - imageSize.x) * 0.5F,
                    cursor.y + (available.y - imageSize.y) * 0.5F));
                // 让视口内容接管左键，避免 ImGui 将轴线拖动当成拖动窗口背景。
                ImGui::InvisibleButton("##SceneViewportImage", imageSize);

                viewportVisible = ImGui::IsItemVisible();
                const ImVec2 imageMin = ImGui::GetItemRectMin();
                if (viewportVisible)
                {
                    // 按交互区域的矩形绘制离屏纹理，并翻转 V 坐标。
                    ImGui::GetWindowDrawList()->AddImage(textureID,
                        imageMin, ImGui::GetItemRectMax(),
                        ImVec2(0.0F, 1.0F), ImVec2(1.0F, 0.0F));
                }
                const auto hoveredEditorEntity = Sandbox::DrawEditorGizmos(m_Scene, m_SceneViewProjection,
                    imageMin, imageSize, m_SelectedEntity, canEditViewport && viewportVisible);
                const bool gizmoOwnsMouse = canEditViewport && viewportVisible &&
                    DrawTranslationGizmo(imageMin, imageSize);

                if (canEditViewport && !m_MouseLook && !gizmoOwnsMouse &&
                    ImGui::IsItemClicked(ImGuiMouseButton_Left))
                {
                    if (hoveredEditorEntity != 0)
                        m_SelectedEntity = hoveredEditorEntity;
                    else
                    {
                        // 用图像本身的矩形换算，面板标题栏和留白不参与拾取。
                        const ImVec2 mouse = ImGui::GetMousePos();
                        const int x = std::clamp(static_cast<int>(
                            (mouse.x - imageMin.x) / imageSize.x * m_SceneFramebuffer->Width()),
                            0, m_SceneFramebuffer->Width() - 1);
                        const int yFromTop = std::clamp(static_cast<int>(
                            (mouse.y - imageMin.y) / imageSize.y * m_SceneFramebuffer->Height()),
                            0, m_SceneFramebuffer->Height() - 1);
                        const int index = m_SceneFramebuffer->ReadPickIndex(
                            x, m_SceneFramebuffer->Height() - 1 - yFromTop);
                        m_SelectedEntity = 0;
                        const auto id = m_LastRenderResult.ResolvePickIndex(index);
                        // 本帧 UI 可能刚删掉实体，读回后再次确认它仍在场景中。
                        if (id != 0 && m_Scene.FindTransform(id))
                            m_SelectedEntity = id;
                    }
                }

                // ImGui 已经收到面板上的点击，只在点中刚提交的图像时启动相机控制。
                const bool canLook = m_Runtime.GetPlayerState().has_value() ||
                    (canEditViewport && !m_PreviewPrimaryCamera && m_TranslationDrag.Entity == 0);
                if (canLook &&
                    ImGui::IsItemClicked(ImGuiMouseButton_Right) && window.IsFocused())
                {
                    SetMouseLook(true);
                }
            }
        }

        if (!viewportVisible)
            m_TranslationDrag = {};
        ImGui::End();
    }
    void SetMouseLook(bool enabled)
    {
        if (m_MouseLook == enabled)
            return;

        m_MouseLook = enabled;
        m_EditorCamera.ResetMouseReference();
        m_PlayerLook.ResetMouseReference();

        // 转向时暂停 ImGui 的鼠标交互，避免同时拖动面板。
        if (ImGui::GetCurrentContext())
        {
            auto& io = ImGui::GetIO();
            if (enabled)
                io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
            else
                io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
        }

        auto& window = MyEngine::Application::Get().GetWindow();
        window.SetCursorCaptured(enabled, m_MouseLookInput);
    }
    void UpdateMouseCapture()
    {
        auto& app = MyEngine::Application::Get();
        auto& window = app.GetWindow();

        // 轮询作为释放事件的补充，切走窗口或松开右键时结束相机控制。
        if (m_MouseLook &&
            (!window.IsFocused() ||
                !MyEngine::Input::IsMouseButtonPressed(
                    MyEngine::MouseButton::Right) ||
                MyEngine::Input::IsKeyPressed(MyEngine::Key::Escape)))
        {
            SetMouseLook(false);
        }
    }

    void UpdateMovement(MyEngine::Timestep timestep)
    {
        // 只有主动进入视口相机模式时，WASD 才会移动编辑器相机。
        if (!m_MouseLook)
            return;

        const float right = static_cast<float>(MyEngine::Input::IsKeyPressed(MyEngine::Key::D))
            - static_cast<float>(MyEngine::Input::IsKeyPressed(MyEngine::Key::A));
        const float forward = static_cast<float>(MyEngine::Input::IsKeyPressed(MyEngine::Key::W))
            - static_cast<float>(MyEngine::Input::IsKeyPressed(MyEngine::Key::S));
        m_EditorCamera.Move(right, forward, timestep);
    }
};

// 游戏应用配置名称并注册 Layer，主循环仍继承引擎实现。
class SandboxApplication final : public MyEngine::Application
{
public:
    explicit SandboxApplication(bool smokeTest)
        : Application({.Name = "MyEngine Sandbox"})
    {
        // make_unique 创建 GameLayer，临时 unique_ptr 可直接转交给 PushLayer。
        // 不需要 new/delete，也不需要对临时值显式 std::move。
        PushLayer(std::make_unique<GameLayer>(smokeTest));
    }
};

} // namespace

namespace MyEngine {

std::unique_ptr<Application> CreateApplication(int argc, char** argv)
{
    // 默认长期运行；命令行 --smoke-test 用于约两秒后退出的验证。
    bool smokeTest = false;
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--smoke-test") smokeTest = true;
    // unique_ptr<SandboxApplication> 转换为 unique_ptr<Application> 返回给 main。
    // Application 的虚析构保证退出时真正销毁 SandboxApplication。
    return std::make_unique<SandboxApplication>(smokeTest);
}

} // namespace MyEngine

// 把引擎提供的 main 定义展开到本编译单元，整个 Sandbox 只能包含一次。
#include <MyEngine/Core/EntryPoint.h>
