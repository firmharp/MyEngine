// 文件职责：验证默认场景的实体配置、动态背包落地，以及 Play 模拟与编辑场景之间的隔离。
// 同时检查骨骼动画、阴影跟随、局部光阴影和编辑器标记。

#include "../src/Editor/DefaultScene.h"
#include "../src/Editor/EditorCamera.h"
#include "../src/Editor/EditorGizmos.h"
#include <MyEngine/Core/Window.h>
#include <MyEngine/Core/Log.h>
#include <MyEngine/Renderer/Model.h>
#include <MyEngine/Renderer/SceneRenderer.h>
#include <MyEngine/Renderer/Framebuffer.h>
#include <MyEngine/Renderer/ToneMapPass.h>
#include <glad/gl.h>
#include <MyEngine/Scene/SceneRuntime.h>
#include <MyEngine/Scene/SceneSerializer.h>
#include <glm/gtc/matrix_transform.hpp>
#include <array>
#include <cmath>
#include <chrono>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace {
    void Check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }

    void TestAnimatorComponent(const std::filesystem::path& assets)
    {
        const auto knight = std::make_shared<MyEngine::Model>(assets / "models/kaykit-knight/knight.gltf");
        const auto cube = std::make_shared<MyEngine::Model>(assets / "models/cube/cube.obj");
        const MyEngine::AnimatorComponent walk{"Walk", false, 0.5F};
        MyEngine::Scene scene;
        const auto primary = scene.CreateEntity("Camera", {}, nullptr, MyEngine::CameraComponent{});
        scene.SetPrimaryCamera(primary);
        const auto first = scene.CreateEntity("Idle Knight", {}, knight);
        const auto second = scene.CreateEntity("Walk Knight", {}, knight);
        const auto fallback = scene.CreateEntity("Unconfigured Knight", {}, knight);
        const auto still = scene.CreateEntity("Static Cube", {}, cube);
        const auto controlled = scene.CreateEntity("Player Start", {}, knight);
        Check(scene.SetAnimator(first, MyEngine::AnimatorComponent{"Idle"}) && scene.SetAnimator(second, walk),
            "Could not set the Animator configuration");
        Check(!scene.SetPlayerSpawn(first) && scene.SetPlayerSpawn(controlled) &&
            !scene.SetAnimator(controlled, walk) && !scene.SetAnimator(still, walk) &&
            !scene.SetAnimator(second, MyEngine::AnimatorComponent{"Missing"}) &&
            !scene.SetAnimator(second, MyEngine::AnimatorComponent{"Walk", true, 0.0F}) &&
            scene.FindAnimator(second)->ClipName == "Walk",
            "Invalid Animator configuration must not replace an existing valid component");
        Check(scene.SetAnimator(fallback, walk) && scene.SetAnimator(fallback, std::nullopt) &&
            !scene.FindAnimator(fallback), "Animator could not be removed");

        struct TemporaryScene
        {
            std::filesystem::path Path;
            ~TemporaryScene() { std::error_code ignored; std::filesystem::remove(Path, ignored); }
        } file{std::filesystem::temp_directory_path() / ("myengine-animator-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".scene")};
        MyEngine::SceneSerializer::Save(scene, file.Path);
        const auto loaded = MyEngine::SceneSerializer::Load(file.Path);
        const auto* config = loaded.FindAnimator(second);
        Check(config && config->ClipName == "Walk" && !config->Loop && config->PlaybackSpeed == 0.5F &&
            loaded.Entities()[1].RenderModel.Asset == loaded.Entities()[2].RenderModel.Asset && !loaded.FindAnimator(fallback),
            "Animator settings or shared model identity did not survive save/load");

        MyEngine::SceneRuntime runtime;
        const MyEngine::PlayerSettings player{};
        const MyEngine::PlayerVisualSettings visual{};
        runtime.Start(loaded, {}, player, knight, visual);
        const auto& asset = *loaded.Entities()[2].RenderModel.Asset;
        const auto idleClip = *loaded.FindAnimator(first)->ResolveClip(asset);
        const auto walkClip = *config->ResolveClip(asset);
        const auto& begin = runtime.Animations();
        Check(begin.at(first).ClipIndex == idleClip && begin.at(second).ClipIndex == walkClip &&
            begin.at(fallback).ClipIndex == 0 && begin.at(controlled).ClipIndex == idleClip && !begin.contains(still),
            "Runtime did not select component, default, and controlled player clips independently");
        const MyEngine::Timestep tick(0.1F);
        runtime.Update(tick);
        Check(std::abs(runtime.Animations().at(first).Seconds - 0.1) < 1e-6 &&
            std::abs(runtime.Animations().at(second).Seconds - 0.05) < 1e-6,
            "The two knights must advance at different speeds");
        for (int i = 0; i < 45; ++i) runtime.Update(tick);
        const auto& once = runtime.Animations().at(second);
        const auto endPose = MyEngine::EvaluatePose(asset, &asset.Clips()[walkClip], asset.Clips()[walkClip].Duration);
        Check(once.Seconds == asset.Clips()[walkClip].Duration &&
            once.Pose.Parts.front().JointMatrices == endPose.Parts.front().JointMatrices &&
            std::abs(runtime.Animations().at(first).Seconds - std::fmod(46.0 * tick.Seconds(),
                asset.Clips()[idleClip].Duration)) < 1e-6,
            "Single playback must hold the final pose while the other entity keeps looping");
        runtime.Stop();
        runtime.Start(loaded, {}, player, knight, visual);
        Check(runtime.Animations().at(second).Seconds == 0.0, "Playback progress leaked across Play sessions");
        runtime.Stop();

        // 换成无效的片段名，加载错误应包含实体名和片段名，不能悄悄回退到首段。
        std::ostringstream contents;
        { std::ifstream saved(file.Path); contents << saved.rdbuf(); }
        auto corrupted = contents.str();
        const auto name = corrupted.find("\"Walk\" 0 0.5");
        Check(name != std::string::npos, "Saved Animator did not contain its quoted clip name");
        corrupted.replace(name, 6, "\"Missing\"");
        { std::ofstream invalid(file.Path); invalid << corrupted; }
        bool rejected = false;
        try { (void)MyEngine::SceneSerializer::Load(file.Path); }
        catch (const std::runtime_error& error)
        {
            const std::string message = error.what();
            rejected = message.find("Walk Knight") != std::string::npos && message.find("Missing") != std::string::npos;
        }
        Check(rejected, "Invalid saved clip did not identify the entity and animation");

        // v19 有单片段 Animator，但没有状态机标记。
        const auto asV19 = [](const std::string& v20) {
            std::istringstream saved(v20);
            std::ostringstream legacy;
            std::string line;
            std::getline(saved, line);
            legacy << "MYENGINE_SCENE 19\n";
            while (std::getline(saved, line))
            {
                if (line.starts_with("Atmosphere ")) continue;
                if (line.starts_with("entity "))
                {
                    Check(line.ends_with(" 0"), "Expected an empty reflection probe marker");
                    line.resize(line.size() - 2);
                }
                if (line.starts_with("entity ") &&
                    (line.find("\"Idle\" 1 1 0") != std::string::npos || line.find("\"Walk\" 0 0.5 0") != std::string::npos))
                    line.resize(line.size() - 2);
                legacy << line << '\n';
            }
            return legacy.str();
        };
        { std::ofstream oldFile(file.Path); oldFile << asV19(contents.str()); }
        const auto legacyAnimator = MyEngine::SceneSerializer::Load(file.Path);
        Check(legacyAnimator.FindAnimator(second) && !legacyAnimator.FindAnimator(second)->StateMachine &&
            legacyAnimator.FindAnimator(second)->PlaybackSpeed == 0.5F, "Could not read a v19 single-clip Animator");

        // 生成一份没有 Animator 字段的 v18 场景，确认旧存档仍然可读。
        scene.SetAnimator(first, std::nullopt);
        scene.SetAnimator(second, std::nullopt);
        MyEngine::SceneSerializer::Save(scene, file.Path);
        std::ostringstream legacy;
        {
            std::ifstream saved(file.Path);
            std::string line;
            std::getline(saved, line);
            legacy << "MYENGINE_SCENE 18\n";
            while (std::getline(saved, line))
            {
                if (line.starts_with("Atmosphere ")) continue;
                if (line.starts_with("entity "))
                {
                    Check(line.ends_with(" 0"), "Expected an empty reflection probe marker");
                    line.resize(line.size() - 2);
                    Check(line.ends_with(" 0"), "Expected an empty Animator marker");
                    line.resize(line.size() - 2);
                }
                legacy << line << '\n';
            }
        }
        { std::ofstream oldFile(file.Path); oldFile << legacy.str(); }
        const auto oldScene = MyEngine::SceneSerializer::Load(file.Path);
        Check(!oldScene.FindAnimator(first) && !oldScene.FindAnimator(second) && oldScene.PlayerSpawn() &&
            oldScene.PlayerSpawn()->ID == controlled, "Animator field broke legacy v18 loading");
        MyEngine::Log::Info("AnimatorComponent passed: independent playback, save/load, invalid clips, and legacy scenes.");
    }

    void TestAnimationStateMachine(const std::filesystem::path& assets)
    {
        using namespace MyEngine;
        const auto knight = std::make_shared<Model>(assets / "models/kaykit-knight/knight.gltf");
        AnimationStateMachineDefinition once;
        once.InitialState = 7;
        once.States = {{7, "Walk once", "Walk", false, 1.0F}, {42, "Idle", "Idle", true, 0.5F}};
        once.Transitions = {{7, 42, AnimationCondition::OnFinished, "", 0.0F, 0.18F}};
        AnimationStateMachineDefinition parameter;
        parameter.InitialState = 42;
        parameter.States = {{42, "Idle", "Idle"}, {7, "Walk", "Walk"}, {99, "Run", "Run"}};
        parameter.Parameters = {{"Speed", 0.0F}};
        parameter.Transitions = {{42, 7, AnimationCondition::GreaterEqual, "Speed", 0.25F, 0.18F},
            {42, 99, AnimationCondition::GreaterEqual, "Speed", 0.25F, 0.18F},
            {7, 42, AnimationCondition::Less, "Speed", 0.10F, 0.18F}};

        Scene scene;
        scene.SetPrimaryCamera(scene.CreateEntity("Camera", {}, nullptr, CameraComponent{}));
        const auto onceID = scene.CreateEntity("One-shot knight", {}, knight);
        const auto inputID = scene.CreateEntity("Driven knight", {}, knight);
        const auto otherID = scene.CreateEntity("Independent knight", {}, knight);
        const AnimatorComponent autoDriver{.StateMachine = once};
        const AnimatorComponent inputDriver{.StateMachine = parameter};
        Check(scene.SetAnimator(onceID, autoDriver) && scene.SetAnimator(inputID, inputDriver) &&
            scene.SetAnimator(otherID, inputDriver), "Valid state machines should attach to entities");
        auto invalid = once;
        invalid.States[0].Loop = true;
        Check(!scene.SetAnimator(onceID, AnimatorComponent{.StateMachine = invalid}),
            "A looping state cannot transition on Finished");
        invalid = once;
        invalid.States[0].ClipName = "Idle";
        Check(!scene.SetAnimator(onceID, AnimatorComponent{.StateMachine = invalid}),
            "Transitions between states playing the same clip must be rejected");
        invalid = parameter;
        invalid.Transitions[0].Parameter = "Unknown";
        Check(!scene.SetAnimator(inputID, AnimatorComponent{.StateMachine = invalid}),
            "Missing transition parameter must be rejected");

        struct TemporaryScene
        {
            std::filesystem::path Path;
            ~TemporaryScene() { std::error_code ignored; std::filesystem::remove(Path, ignored); }
        } file{std::filesystem::temp_directory_path() / ("myengine-animation-machine-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".scene")};
        SceneSerializer::Save(scene, file.Path);
        const auto loaded = SceneSerializer::Load(file.Path);
        Check(loaded.FindAnimator(onceID) && loaded.FindAnimator(onceID)->StateMachine == once &&
            loaded.FindAnimator(inputID) && loaded.FindAnimator(inputID)->StateMachine == parameter,
            "State machine configuration or rule order was lost during scene save/load");

        SceneRuntime runtime;
        runtime.Start(loaded, {});
        const auto& playback = runtime.Animations();
        const auto walk = *FindPlayableAnimationClip(*knight, "Walk");
        const auto idle = *FindPlayableAnimationClip(*knight, "Idle");
        const double duration = knight->Clips()[walk].Duration;
        Check(runtime.CurrentAnimatorState(onceID) == 7 && playback.at(onceID).Seconds == 0.0,
            "Initial state should start on its first frame");
        runtime.Update(Timestep(static_cast<float>(duration - 0.05)));
        Check(runtime.CurrentAnimatorState(onceID) == 7, "On Finished fired before the clip completed");
        runtime.Update(Timestep(0.1F));
        Check(runtime.CurrentAnimatorState(onceID) == 42 && playback.at(onceID).ClipIndex == idle &&
            playback.at(onceID).Seconds == 0.0 && playback.at(onceID).Transition &&
            playback.at(onceID).Transition->SourceSeconds == duration, "On Finished must fade from Walk's last frame");
        runtime.Update(Timestep(0.1F));
        Check(playback.at(onceID).Transition && std::abs(playback.at(onceID).Transition->Elapsed - 0.1) < 1e-6 &&
            std::abs(playback.at(onceID).Seconds - 0.05) < 1e-6,
            "Half-speed state must not slow the transition clock");
        runtime.Update(Timestep(0.09F));
        Check(!playback.at(onceID).Transition, "A 0.18-second fade must finish after 0.19 seconds");

        Check(runtime.SetAnimatorFloat(inputID, "Speed", 0.3F) && !runtime.SetAnimatorFloat(inputID, "Unknown", 1.0F),
            "Runtime must accept only declared parameters");
        runtime.Update(Timestep(0.016F));
        Check(runtime.CurrentAnimatorState(inputID) == 7 && runtime.CurrentAnimatorState(otherID) == 42 &&
            runtime.GetAnimatorFloat(otherID, "Speed") == 0.0F,
            "Matching rule priority or per-entity parameter isolation failed");
        Check(runtime.SetAnimatorFloat(inputID, "Speed", 0.0F), "Could not lower the runtime speed parameter");
        runtime.Update(Timestep(0.016F));
        Check(runtime.CurrentAnimatorState(inputID) == 42 && playback.at(inputID).Transition &&
            playback.at(inputID).Transition->InterruptedPose, "Returning to Idle must reuse interrupted-pose blending");
        runtime.Stop();
        runtime.Start(loaded, {});
        Check(runtime.CurrentAnimatorState(onceID) == 7 && runtime.GetAnimatorFloat(inputID, "Speed") == 0.0F,
            "Play must restore initial states and default parameters");
        MyEngine::Log::Info("AnimationStateMachine passed: v20, priorities, timing, isolation, and interrupted blending.");
    }

    void TestAnimationPlayer(const std::filesystem::path& assets)
    {
        const auto knight = std::make_shared<MyEngine::Model>(assets / "models/kaykit-knight/knight.gltf");
        const auto& clips = knight->Clips();
        constexpr std::size_t idle = 0, walk = 1, prepare = 5, land = 6;
        MyEngine::AnimationPlayer game, preview;
        game.Bind(knight);
        preview.Bind(knight);
        game.Play(idle);
        preview.Play(walk, false);
        game.Update(clips[idle].Duration * 2.0 + 0.125);
        game.Bind(knight);
        game.Play(idle);
        Check(game.Playback().ClipIndex == idle && std::abs(game.Playback().Seconds - 0.125) < 1e-8 &&
            preview.Playback().Seconds == 0.0 && !game.Finished(),
            "Looping or reselecting the active clip must not affect the other player");

        preview.Update(clips[walk].Duration + 1);
        Check(preview.Finished() && preview.Playback().Seconds == clips[walk].Duration,
            "One-shot playback must hold its final frame");
        preview.Play(walk, true);
        preview.Seek(clips[walk].Duration);
        preview.Update(0.0);
        const auto lastWalk = MyEngine::EvaluatePose(*knight, &clips[walk], clips[walk].Duration);
        Check(!preview.Finished() && preview.Playback().Seconds == clips[walk].Duration &&
            preview.Playback().Pose.Parts.front().JointMatrices == lastWalk.Parts.front().JointMatrices,
            "Seeking to the last frame must work with looping enabled");
        preview.Update(0.075);
        Check(std::abs(preview.Playback().Seconds - 0.075) < 1e-8 &&
            std::abs(game.Playback().Seconds - 0.125) < 1e-8,
            "A seek followed by playback must wrap without changing the game player's clock");

        // 淡出一次性片段时，旧片段仍保留它当时的非循环规则。
        game.Play(land, false);
        game.Seek(clips[land].Duration - 0.01);
        game.Play(idle, true, 0.2);
        game.Update(0.05);
        Check(game.Playback().Transition &&
            game.Playback().Transition->SourceSeconds == clips[land].Duration,
            "Crossfading must retain the outgoing clip's once mode");

        game.Play(prepare, false);
        game.Update(0.0, 0.625F);
        const auto oldPose = game.Playback().Pose.Parts.front().JointMatrices;
        Check(std::abs(game.Playback().Seconds - clips[prepare].Duration * 0.625) < 1e-8,
            "External normalized progress did not select the expected pose time");
        game.Play(land, false, 0.15);
        Check(game.Playback().Transition && game.Playback().Transition->InterruptedPose &&
            game.Playback().Pose.Parts.front().JointMatrices == oldPose,
            "Leaving external playback must blend from the last sampled pose");
        game.Update(0.05);
        const auto blendedPose = game.Playback().Pose.Parts.front().JointMatrices;
        game.Play(walk, true, 0.15);
        Check(game.Playback().Transition && game.Playback().Transition->InterruptedPose &&
            game.Playback().Pose.Parts.front().JointMatrices == blendedPose,
            "Interrupting a crossfade must not skip the current displayed pose");
        game.Seek(0.25);
        Check(!game.Playback().Transition && game.Playback().Seconds == 0.25,
            "Seeking must clear the transition and display the requested time");
        game.Bind(nullptr);
        Check(!game.HasClip() && !game.Finished() && !game.Playback().Asset && preview.HasClip(),
            "Unbinding one player must reset only its playback state");
        MyEngine::Log::Info("AnimationPlayer passed: independent clocks, seek, loop, one-shot, and interrupted fades.");
    }

    void TestKnightLocomotion(const std::filesystem::path& assets)
    {
        const auto knight = std::make_shared<MyEngine::Model>(assets / "models/kaykit-knight/knight.gltf");
        Check(knight->Clips().size() == 7 && knight->Parts().size() == 8 &&
            knight->Materials().front().DiffuseMap && knight->BoundsMax().y > 2.0F,
            "Knight must import its mesh, external palette, and all seven motion clips");
        const auto& prepareClip = knight->Clips()[5];
        const auto& landClip = knight->Clips()[6];
        Check(prepareClip.Name == "LandPrepare" && landClip.Name == "Land" &&
            std::abs(prepareClip.Duration - 0.20) < 0.0001,
            "The source landing clip was not split at the contact frame");
        const auto contactPose = MyEngine::EvaluatePose(*knight, &prepareClip, prepareClip.Duration);
        const auto landStart = MyEngine::EvaluatePose(*knight, &landClip, 0.0);
        const auto nearMatrix = [](const glm::mat4& a, const glm::mat4& b) {
            for (int col = 0; col < 4; ++col)
                if (glm::length(a[col] - b[col]) > 0.0001F) return false;
            return true;
        };
        for (std::size_t i = 0; i < contactPose.Parts.size(); ++i)
        {
            const auto& from = contactPose.Parts[i];
            const auto& to = landStart.Parts[i];
            Check(nearMatrix(from.MeshToAsset, to.MeshToAsset), "Landing cut changed the mesh transform");
            for (std::size_t joint = 0; joint < from.JointMatrices.size(); ++joint)
                Check(nearMatrix(from.JointMatrices[joint], to.JointMatrices[joint]),
                    "LandPrepare and Land must share the same pose at the cut");
        }
        MyEngine::Scene scene;
        const auto camera = scene.CreateEntity("Camera", {}, nullptr, MyEngine::CameraComponent{});
        scene.SetPrimaryCamera(camera);
        MyEngine::TransformComponent floor;
        floor.Position = {0, -0.1F, 0};
        MyEngine::BoxPhysicsComponent body;
        body.Collider.HalfExtents = {4.0F, 0.1F, 4.0F};
        scene.SetBoxPhysics(scene.CreateEntity("Floor", floor), body);
        MyEngine::TransformComponent spawn;
        spawn.Position = {-3, 0.03F, 0};
        spawn.RotationDegrees.y = 180.0F;
        spawn.Scale = glm::vec3(0.77F);
        const auto id = scene.CreateEntity("Player Start", spawn, knight);
        Check(scene.SetPlayerSpawn(id) && !scene.SetBoxPhysics(id, body), "Invalid player start constraints");
        const auto ground = MyEngine::MakePlayerGroundMachine(*knight);
        Check(scene.SetAnimator(id, MyEngine::AnimatorComponent{.StateMachine = ground}),
            "Could not assign the default ground graph to Player Start");
        auto invalidGround = ground;
        invalidGround.States.front().ClipName = "Jump";
        Check(!scene.SetAnimator(id, MyEngine::AnimatorComponent{.StateMachine = invalidGround}),
            "A ground graph must not use clips reserved for airborne movement");

        struct TemporaryScene
        {
            std::filesystem::path Path;
            ~TemporaryScene() { std::error_code ignored; std::filesystem::remove(Path, ignored); }
        } file{std::filesystem::temp_directory_path() / ("myengine-player-start-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".scene")};
        MyEngine::SceneSerializer::Save(scene, file.Path);
        const auto loaded = MyEngine::SceneSerializer::Load(file.Path);
        Check(loaded.PlayerSpawn() && loaded.PlayerSpawn()->Name == "Player Start" &&
            loaded.PlayerSpawn()->Transform.Position == spawn.Position &&
            loaded.PlayerSpawn()->Transform.Scale == spawn.Scale && loaded.FindAnimator(id) &&
            loaded.FindAnimator(id)->StateMachine == ground,
            "Saving and loading did not preserve the editor player start");

        MyEngine::SceneRuntime runtime;
        const MyEngine::PlayerSettings player{.SpawnFeet = {50, 50, 50}};
        const MyEngine::PlayerVisualSettings visual{.YawOffsetDegrees = 180,
            .RunClip = "Run", .JumpClip = "Jump", .FallClip = "Fall",
            .LandPrepareClip = "LandPrepare", .LandClip = "Land"};
        runtime.Start(loaded, {}, player, nullptr, visual);
        const auto playerID = loaded.PlayerSpawn()->ID;
        const auto clip = [&]() -> const std::string& {
            return runtime.ActiveScene()->PlayerSpawn()->RenderModel.Asset->Clips()
                [runtime.Animations().at(playerID).ClipIndex].Name;
        };
        Check(clip() == "Idle" && runtime.GetPlayerState()->Feet == spawn.Position &&
            runtime.ActiveScene()->Entities().size() == loaded.Entities().size(),
            "Play did not reuse the dragged spawn model and its exact position");
        const MyEngine::Timestep tick(1.0F / 60.0F);
        for (int i = 0; i < 10; ++i) runtime.Update(tick);
        runtime.Update(tick, {{1, 0, 0}});
        const float walkStart = runtime.GetPlayerState()->Feet.x;
        runtime.Update(tick, {{1, 0, 0}});
        const float walkDistance = runtime.GetPlayerState()->Feet.x - walkStart;
        Check(clip() == "Walk" && walkDistance > 0.05F && runtime.CurrentAnimatorState(playerID) == 2 &&
            std::abs(runtime.GetAnimatorFloat(playerID, MyEngine::PlayerMoveSpeedParameter).value_or(-1.0F) -
                walkDistance / tick.Seconds()) < 1e-4F &&
            !runtime.SetAnimatorFloat(playerID, MyEngine::PlayerMoveSpeedParameter, 100.0F),
            "Knight ground state did not receive actual, read-only movement speed");
        const float runStart = runtime.GetPlayerState()->Feet.x;
        runtime.Update(tick, {{1, 0, 0}, false, true});
        Check(clip() == "Run" && runtime.CurrentAnimatorState(playerID) == 3 &&
            runtime.GetPlayerState()->Feet.x - runStart > walkDistance * 1.4F,
            "Run should change both pose and physical movement speed");
        runtime.Update(tick, {{0, 0, 0}, true});
        Check(clip() == "Jump" && !runtime.GetPlayerState()->Grounded && runtime.AnimatorSuspended(playerID) &&
            runtime.CurrentAnimatorState(playerID) == 3 && runtime.Animations().at(playerID).Transition &&
            runtime.Animations().at(playerID).Transition->Duration < visual.BlendSeconds,
            "Jump must follow physical takeoff with a short blend");
        bool sawFall = false, sawPrepare = false, sawLanding = false;
        double previousPrepareTime = 0.0;
        for (int i = 0; i < 100 && !sawLanding; ++i)
        {
            runtime.Update(tick);
            const auto state = *runtime.GetPlayerState();
            sawFall |= clip() == "Fall" && !state.Grounded;
            if (clip() == "LandPrepare")
            {
                const double time = runtime.Animations().at(playerID).Seconds;
                Check(sawFall && !state.Grounded && time >= previousPrepareTime && time <= prepareClip.Duration,
                    "Preparation must only play in the air and advance as the ground approaches");
                previousPrepareTime = time;
                sawPrepare = true;
            }
            if (clip() == "Land")
            {
                Check(sawPrepare && state.Grounded && state.LandingImpactSpeed >= visual.MinLandingImpactSpeed,
                    "Land must start on actual impact, not on the ground forecast");
                sawLanding = true;
            }
        }
        Check(sawLanding && previousPrepareTime > 0.08, "Jump must lead to a predicted preparation and true landing");
        for (int i = 0; i < 40 && clip() == "Land"; ++i) runtime.Update(tick);
        Check(clip() == "Idle" && runtime.CurrentAnimatorState(playerID) == 1 && !runtime.AnimatorSuspended(playerID) &&
            runtime.Animations().at(playerID).Seconds == 0.0,
            "Landing must immediately hand off to Idle using the latest speed, without a stale Run frame");
        runtime.Update(tick, {{0, 0, 0}, true});
        for (int i = 0; i < 100 && clip() != "Land"; ++i) runtime.Update(tick);
        Check(clip() == "Land", "Could not re-enter the landing clip on the next jump");
        runtime.Update(tick, {{0, 0, 0}, true});
        Check(clip() == "Jump" && !runtime.GetPlayerState()->Grounded,
            "An immediate next jump must interrupt Land without locking physics");
        for (int i = 0; i < 120 && clip() != "Idle"; ++i) runtime.Update(tick);
        Check(clip() == "Idle", "The player did not settle after jumping during Land");

        // 沿 Z 跑跳，落地时仍按住移动和 Shift，不应冻结物理或丢掉 Run。
        runtime.Update(tick, {{0, 0, 0}, true});
        for (int i = 0; i < 100 && clip() != "Land"; ++i) runtime.Update(tick);
        Check(clip() == "Land", "Running recovery fixture did not land");
        const float feetBeforeRun = runtime.GetPlayerState()->Feet.z;
        const MyEngine::PlayerInput runForward{{0, 0, 1}, false, true};
        runtime.Update(tick, runForward);
        Check(clip() == "Land" && runtime.GetPlayerState()->Feet.z > feetBeforeRun + 0.08F,
            "Land must not pause horizontal player motion");
        for (int i = 0; i < 32 && clip() != "Run"; ++i) runtime.Update(tick, runForward);
        Check(clip() == "Run", "Land must resume Run when the player keeps sprinting");

        bool walkedOff = false;
        for (int i = 0; i < 120 && !walkedOff; ++i)
        {
            runtime.Update(tick, {{1, 0, 0}, false, true});
            Check(clip() != "Jump", "Walking off an edge must not play Jump");
            walkedOff = clip() == "Fall" && !runtime.GetPlayerState()->Grounded;
        }
        Check(walkedOff && loaded.PlayerSpawn()->Transform.Position == spawn.Position,
            "Walking off a ledge must enter Fall without moving the editor spawn");
        runtime.Stop();

        // 从矮台阶高度降到地面，不能把轻微位移误判为重落地。
        auto shortDrop = loaded;
        shortDrop.FindTransform(playerID)->Position = {0.0F, 0.17F, 0.0F};
        runtime.Start(shortDrop, {}, player, nullptr, visual);
        for (int i = 0; i < 40; ++i)
        {
            runtime.Update(tick);
            Check(clip() != "LandPrepare" && clip() != "Land", "A small step must not trigger landing recovery");
        }
        Check(runtime.GetPlayerState()->Grounded, "The player did not settle after a small drop");
        runtime.Stop();

        // 窄平台一开始在正下方；空中奔跑后离开预测落脚区，应撤销准备姿势。
        auto narrow = loaded;
        narrow.FindTransform(playerID)->Position = {0.0F, 1.8F, 0.0F};
        auto* narrowFloor = narrow.FindBoxPhysics(narrow.Entities()[1].ID);
        narrowFloor->Collider.HalfExtents.x = 0.20F;
        runtime.Start(narrow, {}, player, nullptr, visual);
        for (int i = 0; i < 100 && clip() != "LandPrepare"; ++i) runtime.Update(tick);
        Check(clip() == "LandPrepare", "The forecast missed the platform directly below");
        runtime.Update(tick, {{1, 0, 0}, false, true});
        Check(clip() == "Fall" && !runtime.GetPlayerState()->Grounded &&
            runtime.Animations().at(playerID).Transition,
            "Leaving the predicted support must blend back to Fall");
        runtime.Stop();
        auto blocked = loaded;
        MyEngine::TransformComponent wall;
        wall.Position = {-1.5F, 1.0F, 0.0F};
        body.Collider.HalfExtents = {0.25F, 1.0F, 2.0F};
        Check(blocked.SetBoxPhysics(blocked.CreateEntity("Wall", wall), body), "Could not add test wall");
        runtime.Start(blocked, {}, player, nullptr, visual);
        for (int i = 0; i < 10; ++i) runtime.Update(tick);
        for (int i = 0; i < 60; ++i) runtime.Update(tick, {{1, 0, 0}, false, true});
        Check(clip() == "Idle" && runtime.GetAnimatorFloat(playerID, MyEngine::PlayerMoveSpeedParameter) < 0.08F,
            "Holding sprint against a wall must not play a ground locomotion clip");
        runtime.Stop();

        auto edited = loaded;
        auto custom = ground;
        for (auto& rule : custom.Transitions)
            if (rule.To == 3) rule.Threshold = 8.0F;
        Check(edited.SetAnimator(playerID, MyEngine::AnimatorComponent{.StateMachine = custom}),
            "Could not change the player animation threshold");
        runtime.Start(edited, {}, player, nullptr, visual);
        for (int i = 0; i < 10; ++i) runtime.Update(tick);
        runtime.Update(tick, {{1, 0, 0}, false, true});
        Check(clip() == "Walk" && runtime.GetAnimatorFloat(playerID, MyEngine::PlayerMoveSpeedParameter) > 6.0F,
            "An edited graph must override animation selection without changing physics speed");
        MyEngine::Log::Info("Knight passed: saved spawn, forecast cancellation, impact recovery, and sprint resume.");
    }

    void TestAnimatedPlayer(const std::filesystem::path& assets)
    {
        const auto model = std::make_shared<MyEngine::Model>(assets / "models/player/player.gltf");
        Check(model->Clips().size() == 2 && model->Parts().front().Joints.size() == 16 &&
            model->Materials().front().DiffuseMap && std::abs(model->BoundsMin().y) < 0.001F &&
            std::abs(model->BoundsMax().y - 1.8F) < 0.001F, "Player model lost its rig, palette or feet alignment");

        MyEngine::Scene scene;
        const auto cameraID = scene.CreateEntity("Camera", {}, nullptr, MyEngine::CameraComponent{});
        scene.SetPrimaryCamera(cameraID);
        const auto addCollider = [&](const char* name, glm::vec3 center, glm::vec3 halfExtents) {
            MyEngine::TransformComponent pose;
            pose.Position = center;
            MyEngine::BoxPhysicsComponent box;
            box.Collider.HalfExtents = halfExtents;
            Check(scene.SetBoxPhysics(scene.CreateEntity(name, pose), box), "Could not add a player test collider");
        };
        addCollider("Floor", {0, -0.1F, 0}, {20, 0.1F, 20});
        addCollider("Wall", {4, 1, 0}, {0.25F, 1, 5});

        MyEngine::SceneRuntime runtime;
        const MyEngine::PlayerSettings player{.SpawnFeet = {0, 0.05F, 0}};
        const MyEngine::PlayerVisualSettings visual{.Scale = 0.92F, .FeetOffsetY = 0.03F, .YawOffsetDegrees = 10};
        runtime.Start(scene, {}, player, model, visual);
        const auto id = runtime.ActiveScene()->Entities().back().ID;
        const auto playback = [&]() -> const MyEngine::AnimationPlayback& { return runtime.Animations().at(id); };
        const auto clip = [&]() -> const std::string& { return model->Clips()[playback().ClipIndex].Name; };
        const auto transform = [&]() -> const MyEngine::TransformComponent& {
            return runtime.ActiveScene()->Entities().back().Transform;
        };
        const auto& modelPart = model->Parts().front();
        const auto matrices = [&]() -> const std::vector<glm::mat4>& {
            return playback().Pose.Parts.front().JointMatrices;
        };
        Check(clip() == "Idle" && playback().Seconds == 0 && transform().Scale == glm::vec3(visual.Scale) &&
            std::abs(transform().Position.y - player.SpawnFeet.y - visual.FeetOffsetY) < 0.001F,
            "Play did not initialize the human in Idle with the configured visual transform");

        const MyEngine::Timestep tick(1.0F / 60.0F);
        for (int frame = 0; frame < 20; ++frame) runtime.Update(tick);
        Check(runtime.GetPlayerState()->Grounded && clip() == "Idle" && playback().Seconds > 0.1,
            "Idle did not advance while the player was standing on the floor");

        const MyEngine::PlayerInput right{{1, 0, 0}};
        const auto yawDelta = [](float to, float from) { return std::remainder(to - from, 360.0F); };
        const float standingYaw = transform().RotationDegrees.y;
        const float targetYaw = -90.0F + visual.YawOffsetDegrees;
        const auto standingPose = matrices();
        const double idleSeconds = playback().Seconds;
        const float standingX = runtime.GetPlayerState()->Feet.x;
        runtime.Update(tick, right);
        Check(clip() == "Walk" && playback().Seconds == 0 && playback().Transition &&
            playback().Transition->SourceSeconds == idleSeconds && matrices() == standingPose &&
            runtime.GetPlayerState()->Feet.x > standingX,
            "Entering Walk must preserve the idle pose on the switch frame without delaying physics");
        Check(std::abs(yawDelta(transform().RotationDegrees.y, standingYaw) +
            visual.TurnSpeedDegreesPerSecond * tick.Seconds()) < 0.01F,
            "A 90-degree change in travel direction must only rotate by one frame's yaw budget");
        const float walkingYaw = transform().RotationDegrees.y;
        const glm::vec3 walkingFeet = runtime.GetPlayerState()->Feet;
        const MyEngine::Timestep substep(1.0F / 240.0F);
        runtime.Update(substep); // 没有物理步：沿用之前的目标角度，继续平滑转身。
        Check(clip() == "Walk" && playback().Seconds > 0 && playback().Transition &&
            playback().Transition->SourceSeconds > idleSeconds && playback().Transition->Elapsed > 0,
            "Both clips and the fade must advance even without a physics tick");
        Check(runtime.GetPlayerState()->Feet == walkingFeet &&
            std::abs(yawDelta(transform().RotationDegrees.y, walkingYaw) +
                visual.TurnSpeedDegreesPerSecond * substep.Seconds()) < 0.01F,
            "The visual yaw must continue toward its prior target on frames with no physics tick");
        for (int frame = 0; frame < 18; ++frame) runtime.Update(tick, right);
        Check(std::abs(yawDelta(targetYaw, transform().RotationDegrees.y)) < 0.01F,
            "The visual yaw did not converge to the direction of travel");
        const auto pureWalk = MyEngine::EvaluatePose(*model, &model->Clips()[playback().ClipIndex], playback().Seconds);
        Check(clip() == "Walk" && playback().Seconds > 0.2 && !playback().Transition &&
            matrices() != standingPose && matrices() == pureWalk.Parts.front().JointMatrices,
            "After the fade the player must match the pure walking pose at its current playback time");

        MyEngine::RenderCamera camera;
        const auto pivot = runtime.GetPlayerState()->Feet + glm::vec3(0, 0.9F, 0);
        camera.Position = pivot + glm::vec3(2, 0.6F, 3);
        camera.View = glm::lookAt(camera.Position, pivot, glm::vec3(0, 1, 0));
        camera.Projection = glm::perspective(glm::radians(45.0F), 1.0F, 0.1F, 20.0F);
        const auto capture = [&] {
            return MyEngine::RenderSnapshot::Capture(*runtime.ActiveScene(), camera, {}, 3, &runtime.Animations());
        };
        auto frame = capture();
        Check(frame.Items().size() == 1 && frame.Items().front().Pose &&
            frame.Items().front().Pose->Parts.front().JointMatrices == playback().Pose.Parts.front().JointMatrices,
            "The render snapshot did not contain the live player skin pose");
        MyEngine::SceneRenderer renderer(assets / "shaders/model.vert", assets / "shaders/model.frag",
            assets / "shaders/shadow.vert", assets / "shaders/shadow.frag");
        MyEngine::Framebuffer target(96, 96, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
        const auto result = renderer.Render(frame, target);
        Check(result.ResolvePickIndex(target.ReadPickIndex(48, 48)) == id,
            "The skinned human was not rendered at the third-person target");
        runtime.SetPlayerVisualVisible(false);
        Check(capture().Items().empty(), "First person still rendered the skinned player");
        runtime.SetPlayerVisualVisible(true);

        const auto walkingPose = matrices();
        runtime.Update(tick);
        Check(clip() == "Idle" && playback().Seconds == 0 && playback().Transition && matrices() == walkingPose,
            "Releasing movement must preserve Walk's last displayed pose on the switch frame");
        for (int step = 0; step < 5; ++step) runtime.Update(tick);
        Check(playback().Transition && !playback().Transition->InterruptedPose,
            "Walk to Idle ended before the configured blend duration");

        // 找出一根只被 Walk 动画驱动的关节（如膝盖），验证它朝默认局部姿势混合。
        const auto& transition = *playback().Transition;
        const auto walkLocal = MyEngine::SampleLocalPose(*model, &model->Clips()[transition.SourceClipIndex],
            transition.SourceSeconds);
        const auto idleLocal = MyEngine::SampleLocalPose(*model, &model->Clips()[playback().ClipIndex], playback().Seconds);
        const float u = static_cast<float>(transition.Elapsed / visual.BlendSeconds);
        const float alpha = u * u * (3 - 2 * u);
        bool checkedUnkeyedJoint = false;
        for (const auto& joint : modelPart.Joints)
        {
            const auto i = joint.Node;
            if (!walkLocal[i] || idleLocal[i]) continue;
            const auto& from = *walkLocal[i];
            const auto& to = model->Nodes()[i].DefaultTRS;
            const auto expected = glm::normalize(glm::slerp(from.Rotation, to.Rotation, alpha));
            const auto& mixed = *playback().LocalPose[i];
            Check(glm::length(mixed.Translation - glm::mix(from.Translation, to.Translation, alpha)) < 0.0001F &&
                glm::length(mixed.Scale - glm::mix(from.Scale, to.Scale, alpha)) < 0.0001F &&
                std::abs(glm::dot(expected, mixed.Rotation)) > 0.9999F,
                "A joint absent from Idle did not blend toward its default local transform");
            checkedUnkeyedJoint = true;
        }
        Check(checkedUnkeyedJoint, "Player fixture has no Walk-only joint to check the default pose fallback");
        const auto partiallyIdle = matrices();
        Check(partiallyIdle != walkingPose &&
            partiallyIdle != MyEngine::BuildAnimationPose(*model, idleLocal).Parts.front().JointMatrices,
            "The midpoint should differ from both playback endpoints");

        runtime.Update(tick, right);
        Check(clip() == "Walk" && playback().Transition && playback().Transition->InterruptedPose &&
            matrices() == partiallyIdle, "Interrupting a fade must preserve the current blended bone matrices");
        for (int step = 0; step < 12; ++step) runtime.Update(tick, right);
        Check(!playback().Transition && matrices() ==
            MyEngine::EvaluatePose(*model, &model->Clips()[playback().ClipIndex], playback().Seconds)
                .Parts.front().JointMatrices, "The interrupted fade did not finish on the new Walk clip");
        for (int step = 0; step < 130; ++step) runtime.Update(tick, right);
        Check(clip() == "Idle" && !playback().Transition && runtime.GetPlayerState()->Feet.x > 3.0F &&
            runtime.GetPlayerState()->Feet.x < 3.65F &&
            std::abs(transform().Position.y - runtime.GetPlayerState()->Feet.y - visual.FeetOffsetY) < 0.001F,
            "The player walked in place against the wall or lost its visual feet offset");
        runtime.Stop();
        Check(runtime.Animations().empty() && scene.Entities().size() == 3,
            "Stop did not discard the player and its animation without modifying the editor scene");
        runtime.Start(scene, {}, player, model, visual);
        const auto restarted = runtime.ActiveScene()->Entities().back().ID;
        Check(runtime.Animations().at(restarted).Seconds == 0 && !runtime.Animations().at(restarted).Transition &&
            model->Clips()[runtime.Animations().at(restarted).ClipIndex].Name == "Idle",
            "Play reused a previous player animation clock");
        runtime.Stop();

        // 从编辑器出生点的 +179° 朝 -179° 转向，验证走 +2° 而非反向转 358°。
        MyEngine::TransformComponent spawn;
        spawn.Position = player.SpawnFeet;
        spawn.RotationDegrees.y = 179.0F;
        const auto spawnID = scene.CreateEntity("Facing test", spawn, model);
        Check(scene.SetPlayerSpawn(spawnID), "Could not set the yaw test spawn");
        auto slowTurn = visual;
        slowTurn.TurnSpeedDegreesPerSecond = 60.0F;
        runtime.Start(scene, {}, player, model, slowTurn);
        for (int frame = 0; frame < 20; ++frame) runtime.Update(tick);
        Check(transform().RotationDegrees.y == 179.0F, "An idle player must keep the editor spawn's yaw");
        const float desiredHeading = glm::radians(-179.0F - visual.YawOffsetDegrees);
        runtime.Update(tick, {{-std::sin(desiredHeading), 0, -std::cos(desiredHeading)}});
        Check(std::abs(yawDelta(transform().RotationDegrees.y, 179.0F) - 1.0F) < 0.01F,
            "Yaw must take the short path through the 180-degree seam");
        runtime.Update(tick);
        Check(std::abs(yawDelta(transform().RotationDegrees.y, -179.0F)) < 0.01F,
            "Releasing movement must let the player finish turning to the last target");
        runtime.Update(tick);
        Check(std::abs(yawDelta(transform().RotationDegrees.y, -179.0F)) < 0.01F,
            "The idle player must keep the final facing");
        MyEngine::Log::Info("Animated player passed: local pose blending, wall, GPU visibility, and smooth yaw.");
    }

    void TestSkeletalAnimation(const std::filesystem::path& assets, const std::shared_ptr<const MyEngine::Model>& cube)
    {
        const auto strip = std::make_shared<MyEngine::Model>(assets / "models/skinning-demo/bending-strip.gltf");
        Check(strip->Parts().size() == 1 && strip->Parts().front().Joints.size() == 2 &&
            strip->Clips().size() == 1 && strip->Clips().front().Name == "Bend" &&
            std::abs(strip->Clips().front().Duration - 2.8) < 0.001,
            "The glTF demo should retain two joints and one 2.8-second clip");
        const auto tip = std::size_t{1};
        const glm::vec4 top(0, 2, 0, 1);
        Check(strip->DefaultPose() && glm::length(strip->DefaultPose()->Parts.front().JointMatrices[tip] * top - top) < 0.001F,
            "The default joint pose should preserve the mesh bind coordinates");

        MyEngine::Scene scene;
        MyEngine::TransformComponent groundPose;
        groundPose.Position.y = -0.05F;
        groundPose.Scale = {8, 0.1F, 8};
        scene.CreateEntity("Floor", groundPose, cube);
        const auto demo = scene.CreateEntity("Animated strip", {}, strip);
        scene.FindModel(demo)->Overrides.DiffuseTint = glm::vec3(0.1F, 0.68F, 0.86F);
        const auto primary = scene.CreateEntity("Camera", {}, nullptr, MyEngine::CameraComponent{});
        scene.SetPrimaryCamera(primary);
        MyEngine::TransformComponent lightPose;
        lightPose.RotationDegrees = {-45, -55, 0};
        const auto sun = scene.CreateEntity("Sun", lightPose);
        MyEngine::LightComponent sunlight;
        sunlight.Shadows.Enabled = true;
        sunlight.Shadows.UseCSM = true;
        sunlight.Shadows.Filter.Enabled = false;
        scene.SetLight(sun, sunlight);

        MyEngine::RenderCamera camera;
        camera.Position = {-2.0F, 4.5F, 6.0F};
        camera.View = glm::lookAt(camera.Position, glm::vec3(0.0F, 0.75F, 0.0F), glm::vec3(0, 1, 0));
        constexpr int width = 320, height = 240;
        camera.Projection = glm::perspective(glm::radians(45.0F), static_cast<float>(width) / height, 0.1F, 40.0F);
        MyEngine::RenderSettings settings;
        std::uint64_t frame = 0;
        MyEngine::SceneRuntime runtime;
        runtime.Start(scene, {}); // 没有刚体。动画仍需播放。
        const auto capture = [&](const MyEngine::Scene& source) {
            return MyEngine::RenderSnapshot::Capture(source, camera, settings, ++frame, &runtime.Animations());
        };
        const auto straight = capture(*runtime.ActiveScene());
        runtime.Update(MyEngine::Timestep(0.35F));
        const auto mid = runtime.Animations().at(demo).Pose.Parts.front().JointMatrices[tip] * top;
        Check(std::abs(mid.x - std::sin(glm::radians(35.0F))) < 0.002F,
            "Animation midpoint should interpolate the joint rotation");
        runtime.Update(MyEngine::Timestep(0.35F));
        const auto bent = capture(*runtime.ActiveScene());
        const auto& pose = *bent.Items()[1].Pose;
        const auto bentTip = pose.Parts.front().JointMatrices[tip] * top;
        Check(bentTip.x > 0.9F && pose.Bounds.Max.x >= bentTip.x &&
            glm::length(straight.Items()[1].Pose->Parts.front().JointMatrices[tip] * top - top) < 0.001F,
            "A later frame should bend the mesh without changing the earlier snapshot");

        MyEngine::SceneRenderer renderer(assets / "shaders/model.vert", assets / "shaders/model.frag",
            assets / "shaders/shadow.vert", assets / "shaders/shadow.frag");
        MyEngine::Framebuffer target(width, height, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
        const auto draw = [&](const MyEngine::RenderSnapshot& snapshot) {
            (void)renderer.Render(snapshot, target);
            std::vector<float> red(width * height);
            glBindTexture(GL_TEXTURE_2D, target.ColorTextureID());
            glGetTexImage(GL_TEXTURE_2D, 0, GL_RED, GL_FLOAT, red.data());
            return red;
        };
        auto unshadowed = scene;
        unshadowed.FindLight(sun)->Shadows.Enabled = false;
        const auto lit = draw(capture(unshadowed));
        const auto before = draw(straight);
        const auto after = draw(bent);
        const auto project = [&](const glm::vec4& point) {
            const auto clip = camera.Projection * camera.View * point;
            return glm::ivec2((glm::vec2(clip) / clip.w * 0.5F + 0.5F) * glm::vec2(width, height));
        };
        const glm::ivec2 nearBentTip = project(pose.Parts.front().JointMatrices[tip] * glm::vec4(0, 1.85F, 0, 1));
        Check(target.ReadPickIndex(nearBentTip.x, nearBentTip.y) == 1,
            "The bent geometry should cover the tip's projected position");

        int movedShadow = 0;
        for (int i = 0; i < width * height; ++i)
            if (lit[i] - after[i] > 0.025F && before[i] - after[i] > 0.025F &&
                target.ReadPickIndex(i % width, i / width) == 0)
                ++movedShadow;
        MyEngine::Log::Info("Animated CSM shadow moved onto ", movedShadow, " floor pixels.");
        Check(movedShadow > 20, "Animation should move the shadow onto new floor pixels");

        settings.MSAASamples = 4;
        settings.SSAO.Enabled = true;
        const auto combined = renderer.Render(capture(*runtime.ActiveScene()), target);
        Check(combined.AmbientOcclusionTexture && combined.ResolvePickIndex(
            target.ReadPickIndex(nearBentTip.x, nearBentTip.y)) == demo && glGetError() == GL_NO_ERROR,
            "SSAO and the MSAA picking path must accept the animated mesh");

        runtime.Update(MyEngine::Timestep(2.2F));
        Check(std::abs(runtime.Animations().at(demo).Seconds - 0.1) < 0.001,
            "Playback did not wrap to the start of the clip");
        runtime.Stop();
        Check(runtime.Animations().empty() && !runtime.ActiveScene(), "Stop did not discard animation playback state");
        MyEngine::Log::Info("Skeletal animation passed: bind pose, interpolation, loop, picking and CSM shadows.");
    }

    void TestDefaultSceneRendering(const std::filesystem::path& assets,
        const std::shared_ptr<const MyEngine::Model>& backpack, const std::shared_ptr<const MyEngine::Model>& cube,
        const std::shared_ptr<const MyEngine::Model>& sphere,
        const std::shared_ptr<const MyEngine::Texture2D>& backpackNormal)
    {
        MyEngine::SceneRenderer renderer(assets / "shaders/model.vert", assets / "shaders/model.frag",
            assets / "shaders/shadow.vert", assets / "shaders/shadow.frag");
        MyEngine::ToneMapPass toneMap(assets / "shaders/tonemap.vert", assets / "shaders/tonemap.frag");
        MyEngine::Framebuffer hdr(320, 180, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
        MyEngine::Framebuffer display(320, 180, {.EnablePicking = false, .EnableDepth = false});
        MyEngine::RenderCamera camera;
        camera.Position = {0,3,13};
        camera.View = glm::lookAt(camera.Position, glm::vec3(0), glm::vec3(0,1,0));
        camera.Projection = glm::perspective(glm::radians(45.0F), 320.0F / 180, 0.1F, 100.0F);
        {
            auto scene = Sandbox::CreateDefaultScene(backpack, cube, sphere, backpackNormal);
            const auto left = scene.Entities()[1].ID;
            auto closeCamera = camera;
            closeCamera.Position = {-2.0F, 1.15F, 4.5F};
            closeCamera.View = glm::lookAt(closeCamera.Position, glm::vec3(-2.0F, 0.5F, 0), glm::vec3(0, 1, 0));
            const auto render = [&]() {
                auto result = renderer.Render(MyEngine::RenderSnapshot::Capture(scene, closeCamera, {}, 89), hdr);
                std::vector<float> pixels(320 * 180 * 4);
                glBindTexture(GL_TEXTURE_2D, hdr.ColorTextureID());
                glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, pixels.data());
                return std::pair{std::move(result), std::move(pixels)};
            };
            const auto mapped = render().second;
            scene.FindModel(left)->Overrides.NormalMap.reset();
            const auto [flatResult, flat] = render();
            int changedPixels = 0;
            float largestDifference = 0.0F;
            for (int y = 0; y < 180; ++y)
                for (int x = 0; x < 320; ++x)
                {
                    const auto offset = (y * 320 + x) * 4;
                    const float difference = std::abs(mapped[offset] - flat[offset]);
                    if (difference > 0.005F && flatResult.ResolvePickIndex(hdr.ReadPickIndex(x, y)) == left)
                    {
                        largestDifference = std::max(largestDifference, difference);
                        ++changedPixels;
                    }
                }
            MyEngine::Log::Info("Backpack normal map: ", changedPixels,
                " pixels changed, max HDR delta ", largestDifference);
            Check(changedPixels > 50, "The backpack normal map should change visible PBR shading");
        }
        for (auto type : {MyEngine::LightType::Point, MyEngine::LightType::Spot})
        {
            auto scene = Sandbox::CreateDefaultScene(backpack, cube, sphere, backpackNormal);
            const auto preset = Sandbox::CreateEditorLightPreset(type);
            Check(preset.Light.LocalShadows.Enabled, "New local lights must cast shadows by default");
            const auto lamp = scene.CreateEntity("Local", preset.Pose);
            scene.SetLight(lamp, preset.Light);
            for (auto mode : {MyEngine::ShadowFilterMode::PCF, MyEngine::ShadowFilterMode::PCSS})
            for (bool solo : {false, true})
            {
                scene.FindLight(lamp)->LocalShadows.Filter.Mode = mode;
                MyEngine::RenderSettings settings;
                if (solo)
                {
                    settings.IsolatedLight = lamp;
                    settings.AmbientLight = glm::vec3(0.03F);
                }
                const auto render = [&](bool shadow) {
                    scene.FindLight(lamp)->LocalShadows.Enabled = shadow;
                    const auto snapshot = MyEngine::RenderSnapshot::Capture(scene, camera, settings, 90);
                    if (solo) Check(snapshot.DirectionalLights().empty() &&
                        snapshot.PointLights().size() + snapshot.SpotLights().size() == 1,
                        "Solo preview leaked other lights");
                    (void)renderer.Render(snapshot, hdr);
                    toneMap.Render(hdr, display, 0);
                    std::vector<unsigned char> colors(320 * 180 * 4);
                    glBindTexture(GL_TEXTURE_2D, display.ColorTextureID());
                    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, colors.data());
                    return colors;
                };
                const auto bright = render(false);
                render(true);
                const auto original = scene;
                scene.DestroyEntity(scene.Entities()[2].ID);
                scene.DestroyEntity(scene.Entities()[1].ID);
                const auto noCasters = render(true);
                scene = original;
                const auto dark = render(true);
                int changedGround = 0, maximumDelta = 0;
                for (int y = 0; y < 180; ++y)
                    for (int x = 0; x < 320; ++x)
                    {
                        const auto offset = (y * 320 + x) * 4;
                        const int delta = bright[offset] - dark[offset];
                        if (delta >= 8 && noCasters[offset] - dark[offset] >= 8 && hdr.ReadPickIndex(x, y) == 0)
                        {
                            ++changedGround;
                            maximumDelta = std::max(maximumDelta, delta);
                        }
                    }
                MyEngine::Log::Info(type == MyEngine::LightType::Point ? "Point" : "Spot",
                    mode == MyEngine::ShadowFilterMode::PCSS ? " PCSS" : " PCF",
                    solo ? " solo" : " with sun", " ground shadow: ", changedGround,
                    " pixels, max display difference ", maximumDelta, "/255");
                Check(changedGround > 20, "Default local light shadow is not visibly present on real backpack scene ground");
            }
        }
        Check(glGetError() == GL_NO_ERROR, "GL error in real scene shadow visibility tests");
    }
}
int main(int argc, char** argv)
{
    try
    {
        if (argc != 2) throw std::runtime_error("Expected assets directory");
        const std::filesystem::path assets(argv[1]);
        auto window = MyEngine::Window::Create({"Editor scene tests", 640, 480, false});
        auto backpack = std::make_shared<MyEngine::Model>(assets / "models/backpack/backpack.obj");
        auto cube = std::make_shared<MyEngine::Model>(assets / "models/cube/cube.obj");
        auto sphere = std::make_shared<MyEngine::Model>(assets / "models/sphere/sphere.obj");
        const auto backpackNormal = std::make_shared<MyEngine::Texture2D>(assets / "models/backpack/normal.png");
        auto scene = Sandbox::CreateDefaultScene(backpack, cube, sphere, backpackNormal);
        Check(scene.Entities().size() == 6 && scene.PrimaryCamera(),
            "Default scene requires ground, two backpacks, sun, primary camera and metal sphere");
        const auto& metalSphere = scene.Entities().back();
        const auto& sphereMaterial = metalSphere.RenderModel.Overrides;
        Check(metalSphere.RenderModel.Asset == sphere && sphereMaterial.Shading == MyEngine::ShadingModel::PBR &&
            sphereMaterial.Metallic == 1.0F && sphereMaterial.Roughness && *sphereMaterial.Roughness < 0.25F,
            "The default IBL sphere needs a low-roughness PBR metal material");
        const auto& floor = scene.Entities()[0];
        Check(floor.BoxPhysics && floor.BoxPhysics->Body.Type == MyEngine::RigidBodyType::Static,
            "Ground requires a static rigid body");
        Check(scene.Entities()[3].Light && scene.Entities()[3].Light->Shadows.Enabled,
            "Default directional light/shadow missing");
        std::array<float, 2> initial{};
        for (int i = 0; i < 2; ++i)
        {
            const auto& entity = scene.Entities()[i + 1];
            Check(entity.RenderModel.Asset == backpack && entity.BoxPhysics &&
                entity.BoxPhysics->Body.Type == MyEngine::RigidBodyType::Dynamic,
                "Backpack requires shared mesh and dynamic physics");
            const auto half = entity.BoxPhysics->Collider.HalfExtents;
            const auto offset = entity.BoxPhysics->Collider.Offset;
            Check(glm::length(offset - (backpack->BoundsMin() + backpack->BoundsMax()) * 0.5F) < 0.001F &&
                glm::length(half - (backpack->BoundsMax() - backpack->BoundsMin()) * 0.5F) < 0.001F,
                "Backpack collider does not match local model bounds");
            initial[i] = entity.Transform.Position.y;
        }
        MyEngine::SceneRuntime runtime;
        runtime.Start(scene, {});
        for (int frame = 0; frame < 240; ++frame) runtime.Update(MyEngine::Timestep(1.0F / 60.0F));
        for (int i = 0; i < 2; ++i)
        {
            const auto& entity = runtime.ActiveScene()->Entities()[i + 1];
            const auto center = entity.Transform.Matrix() * glm::vec4(entity.BoxPhysics->Collider.Offset, 1);
            const float halfY = entity.BoxPhysics->Collider.HalfExtents.y * entity.Transform.Scale.y;
            Check(entity.Transform.Position.y < initial[i] - 0.5F &&
                std::abs(center.y - halfY + 2.0F) < 0.1F,
                "Backpack did not fall and settle on ground");
            Check(scene.Entities()[i + 1].Transform.Position.y == initial[i], "Play mutated editor scene");
        }
        runtime.Stop();
        Check(!runtime.ActiveScene(), "Stop failed to discard runtime scene");

        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = {640, 480};
        io.DeltaTime = 1.0F / 60.0F;
        unsigned char* pixels = nullptr;
        int width = 0, height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

        // 在真实默认场景里从玩家出生点走到左侧背包，再从正前方推它。
        const MyEngine::PlayerSettings player{.SpawnFeet = {0.0F, -1.95F, 5.0F}};
        const auto capsule = Sandbox::CreatePlayerCapsuleModel(player);
        Check(std::abs(capsule->BoundsMin().y) < 0.0001F &&
            std::abs(capsule->BoundsMax().y - player.Height) < 0.0001F &&
            std::abs(capsule->BoundsMax().x - player.Radius) < 0.0001F,
            "Player visualization does not match the capsule bounds");
        const MyEngine::Timestep tick(1.0F / 60.0F);
        runtime.Start(scene, {}, player, capsule);
        for (int frame = 0; frame < 180; ++frame) runtime.Update(tick);
        Check(runtime.GetPlayerState()->Grounded, "Player did not settle on the default floor");
        const auto playerID = runtime.ActiveScene()->Entities().back().ID;
        const auto visibleSnapshot = [&] {
            return MyEngine::RenderSnapshot::Capture(*runtime.ActiveScene(), {}, {}, 1);
        };
        const auto visible = visibleSnapshot();
        Check(visible.Items().back().Entity == playerID && visible.Items().back().Asset == capsule,
            "Third person should include the runtime capsule");
        runtime.SetPlayerVisualVisible(false);
        Check(visibleSnapshot().Items().size() + 1 == visible.Items().size(),
            "First person still included the capsule");
        runtime.SetPlayerVisualVisible(true);
        Check(visibleSnapshot().Items().back().Entity == playerID, "Player capsule could not be shown again");
        {
            MyEngine::RenderCamera camera;
            const auto pivot = runtime.GetPlayerState()->Feet + glm::vec3(0.0F, player.Height * 0.55F, 0.0F);
            camera.Position = pivot + glm::vec3(0.0F, 0.7F, 3.5F);
            camera.View = glm::lookAt(camera.Position, pivot, glm::vec3(0, 1, 0));
            camera.Projection = glm::perspective(glm::radians(45.0F), 1.0F, 0.1F, 50.0F);
            MyEngine::SceneRenderer renderer(assets / "shaders/model.vert", assets / "shaders/model.frag",
                assets / "shaders/shadow.vert", assets / "shaders/shadow.frag");
            MyEngine::Framebuffer target(64, 64, {.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F});
            const auto result = renderer.Render(
                MyEngine::RenderSnapshot::Capture(*runtime.ActiveScene(), camera, {}, 2), target);
            Check(result.ResolvePickIndex(target.ReadPickIndex(32, 32)) == playerID,
                "Player capsule did not render at the center of a third-person view");
        }

        // 通过窗口后端使用的 ImGui 键事件队列喂输入，并模拟通用捕获为真。
        const Sandbox::CameraLook look;
        const auto holdKey = [&](ImGuiKey key, int frames) {
            io.AddKeyEvent(key, true);
            for (int frame = 0; frame < frames; ++frame)
            {
                ImGui::CaptureKeyboardFromApp(true);
                ImGui::NewFrame();
                const auto input = Sandbox::ReadPlayerControls(look, true);
                Check(io.WantCaptureKeyboard && glm::length(input.MoveDirection) > 0.9F,
                    "UI capture suppressed game movement");
                Check(glm::length(Sandbox::ReadPlayerControls(look, false).MoveDirection) == 0.0F,
                    "Player accepted keyboard input while the window was unfocused");
                ImGui::EndFrame();
                runtime.Update(tick, input);
            }
            io.AddKeyEvent(key, false);
        };
        const float backpackZ = runtime.ActiveScene()->Entities()[1].Transform.Position.z;
        holdKey(ImGuiKey_A, 30);
        holdKey(ImGuiKey_W, 85);
        const auto moved = visibleSnapshot();
        Check(glm::vec3(moved.Items().back().WorldTransform[3]) == runtime.GetPlayerState()->Feet &&
            glm::length(runtime.GetPlayerState()->Feet - player.SpawnFeet) > 2.0F,
            "The capsule did not follow the physics position after keyboard movement");
        const float pushedZ = runtime.ActiveScene()->Entities()[1].Transform.Position.z;
        Check(pushedZ < backpackZ - 0.25F && std::abs(scene.Entities()[1].Transform.Position.z) < 0.001F,
            "Player could not push the default backpack without modifying the editor scene");
        runtime.Stop();
        TestAnimationPlayer(assets);
        TestAnimatorComponent(assets);
        TestAnimationStateMachine(assets);
        TestAnimatedPlayer(assets);
        TestKnightLocomotion(assets);
        TestSkeletalAnimation(assets, cube);
        TestDefaultSceneRendering(assets, backpack, cube, sphere, backpackNormal);

        // 标记绘制到 ImGui 编辑器叠加层；运行模式必须完全不提交标记顶点。
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({640, 480});
        ImGui::Begin("Viewport");
        auto* draw = ImGui::GetWindowDrawList();
        MyEngine::Scene icons;
        const auto vp = glm::perspective(glm::radians(60.0F), 640.0F / 480.0F, 0.1F, 100.0F) *
            glm::lookAt(glm::vec3(0, 0, 8), glm::vec3(0), glm::vec3(0, 1, 0));
        for (auto type : {MyEngine::LightType::Directional, MyEngine::LightType::Point, MyEngine::LightType::Spot})
        {
            icons.Clear();
            const auto id = icons.CreateEntity("Light", {});
            MyEngine::LightComponent light;
            light.Type = type;
            icons.SetLight(id, light);
            io.MousePos = {320, 240};
            const int before = draw->VtxBuffer.Size;
            Check(Sandbox::DrawEditorGizmos(icons, vp, {0, 0}, {640, 480}, id, true) == id &&
                draw->VtxBuffer.Size > before, "Light icon was not drawn or selectable");
            const int editCount = draw->VtxBuffer.Size;
            Check(Sandbox::DrawEditorGizmos(icons, vp, {0, 0}, {640, 480}, id, false) == 0 &&
                draw->VtxBuffer.Size == editCount, "Runtime displayed editor light icons");
            icons.FindTransform(id)->Position.z = 10;
            Check(Sandbox::DrawEditorGizmos(icons, vp, {0, 0}, {640, 480}, id, true) == 0 &&
                draw->VtxBuffer.Size == editCount, "Behind-camera light was drawn or selectable");
        }
        icons.Clear();
        const auto cameraID = icons.CreateEntity("Camera", {}, nullptr, MyEngine::CameraComponent{});
        io.MousePos = {320, 240};
        const int cameraStart = draw->VtxBuffer.Size;
        Check(Sandbox::DrawEditorGizmos(icons, vp, {0, 0}, {640, 480}, cameraID, true) == cameraID,
            "Camera icon is not selectable");
        const int cameraEnd = draw->VtxBuffer.Size;
        Check(cameraEnd > cameraStart + 40, "Camera icon/frustum not drawn");
        std::vector<ImVec2> positions;
        for (int i = cameraStart; i < cameraEnd; ++i) positions.push_back(draw->VtxBuffer[i].pos);
        icons.FindTransform(cameraID)->RotationDegrees.y = 45;
        const int rotatedStart = draw->VtxBuffer.Size;
        Sandbox::DrawEditorGizmos(icons, vp, {0, 0}, {640, 480}, cameraID, true);
        bool rotated = false;
        for (int i = 0; i < static_cast<int>(positions.size()) && rotatedStart + i < draw->VtxBuffer.Size; ++i)
            if (std::abs(positions[i].x - draw->VtxBuffer[rotatedStart + i].pos.x) > 1) rotated = true;
        Check(rotated, "Camera frustum did not follow rotation");
        const int afterCamera = draw->VtxBuffer.Size;
        Check(Sandbox::DrawEditorGizmos(icons, vp, {0, 0}, {640, 480}, cameraID, false) == 0 &&
            draw->VtxBuffer.Size == afterCamera, "Runtime displayed camera gizmo");
        icons.FindTransform(cameraID)->Position.z = 10;
        Check(Sandbox::DrawEditorGizmos(icons, vp, {0, 0}, {640, 480}, cameraID, true) == 0 &&
            draw->VtxBuffer.Size == afterCamera, "Behind-camera camera gizmo was drawn");
        ImGui::End();
        ImGui::Render();
        ImGui::DestroyContext();
        MyEngine::Log::Info("Editor scene passed: default objects and camera, dynamic backpacks landing, Play isolation, light icons and runtime hiding.");
        return 0;
    }
    catch (const std::exception& error)
    {
        MyEngine::Log::Error(error.what());
        return 1;
    }
}
