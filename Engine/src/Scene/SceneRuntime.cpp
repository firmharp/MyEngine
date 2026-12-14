// 文件职责：实现编辑场景到运行副本的切换，以及脚本创建、每帧更新和停止时的清理。
// 用累计时间驱动固定步长物理模拟并回写变换，使 Play 的变化不会直接修改编辑场景。
// 推荐阅读顺序：Start（准备运行世界）→ Update（物理选片段）→ AnimationPlayer（生成姿势）→ Stop。

#include <MyEngine/Scene/SceneRuntime.h>
#include <MyEngine/Physics/PhysicsWorld.h>
#include <MyEngine/Renderer/Model.h>
#include <MyEngine/Scene/NativeScript.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace MyEngine {
namespace {

    // SceneRuntime 只为实体发指令：玩家按物理状态选片段，普通实体按组件配置播放。
    auto UpdateAnimationPlayers(const Scene& scene, std::unordered_map<EntityID, AnimationPlayer>& players,
        std::unordered_map<EntityID, AnimationStateMachine>& machines,
        double elapsed, EntityID playerEntity, std::size_t playerClip, double blendSeconds,
        bool playerLoop = true, std::optional<float> playerProgress = std::nullopt,
        std::optional<float> moveSpeed = std::nullopt, bool groundAnimation = true)
    {
        std::unordered_map<EntityID, AnimationPlayback> frame;
        frame.reserve(players.size());
        for (const auto& entity : scene.Entities())
        {
            const auto& asset = entity.RenderModel.Asset;
            if (!asset || asset->Clips().empty()) continue;
            const bool isPlayer = entity.ID == playerEntity;
            auto& player = players[entity.ID];
            player.Bind(asset);
            if ((!isPlayer || moveSpeed) && entity.Animator && entity.Animator->StateMachine)
            {
                const auto& config = *entity.Animator->StateMachine;
                auto& machine = machines[entity.ID];
                const bool initialized = machine.Matches(config, asset.get());
                if (!initialized && !machine.Start(config, player)) continue;
                if (isPlayer) machine.SetFloat(PlayerMoveSpeedParameter, *moveSpeed);
                if (isPlayer && !groundAnimation)
                    machine.Suspend(); // 同一播放器这帧只由下面的空中逻辑驱动。
                else
                {
                    if (machine.Suspended()) machine.Resume(player, blendSeconds);
                    else if (initialized) machine.Update(player, elapsed);
                    frame.emplace(entity.ID, player.Playback());
                    continue;
                }
            }
            else machines.erase(entity.ID);
            auto clip = isPlayer && playerClip < asset->Clips().size() ? playerClip : 0;
            bool loop = !isPlayer || playerLoop;
            double speed = 1.0;
            if (!isPlayer && entity.Animator)
            {
                const auto configuredClip = entity.Animator->ResolveClip(*asset);
                // 模型若在运行中被换掉，旧片段名不一定有效，不应误播新模型的首段。
                if (!configuredClip) continue;
                clip = *configuredClip;
                loop = entity.Animator->Loop;
                speed = entity.Animator->PlaybackSpeed;
            }
            const bool sameClip = player.HasClip() && player.Playback().ClipIndex == clip;
            player.Play(clip, loop, isPlayer ? blendSeconds : 0.0);
            // 切片段的这一帧保留过渡起点，只提交可能存在的外部进度。
            player.Update(sameClip ? elapsed : 0.0, isPlayer ? playerProgress : std::nullopt, speed);
            frame.emplace(entity.ID, player.Playback());
        }
        // 删除已经离场、或已经换成无动画模型的实体的播放状态。
        std::erase_if(players, [&](const auto& entry) { return !frame.contains(entry.first); });
        std::erase_if(machines, [&](const auto& entry) { return !frame.contains(entry.first); });
        return frame;
    }

    // 启动阶段把片段名转成索引；如果配置有误，直接报告具体哪个动作不能播放。
    std::size_t RequirePlayerClip(const Model& model, const std::string& name)
    {
        const auto& clips = model.Clips();
        const auto clip = std::find_if(clips.begin(), clips.end(), [&](const auto& candidate) {
            return candidate.Name == name && std::isfinite(candidate.Duration) && candidate.Duration > 0.0;
        });
        if (clip == clips.end())
            throw std::runtime_error("Player model is missing a playable '" + name + "' clip: " +
                model.SourcePath().string());
        return static_cast<std::size_t>(clip - clips.begin());
    }

} // namespace

    SceneRuntime::SceneRuntime() = default;

    SceneRuntime::~SceneRuntime()
    {
        Stop();
    }

    void SceneRuntime::Start(const Scene& editorScene, const ScriptFactory& createScript,
        const std::optional<PlayerSettings>& player, std::shared_ptr<const Model> playerModel,
        const std::optional<PlayerVisualSettings>& playerVisual)
    {
        // 1. 确定本次 Play 的起点和动画配置，不修改编辑场景或 Sandbox 原始配置。
        if (m_Scene)
            throw std::logic_error("Scene is already playing.");
        if (!editorScene.PrimaryCamera())
            throw std::runtime_error("Add a primary camera before playing.");

        auto playerConfig = player;
        const auto* spawn = player ? editorScene.PlayerSpawn() : nullptr;
        if (spawn)
        {
            // 编辑器里拖动的是脚底位置；胶囊和显示模型共享这个起点。
            playerConfig->SpawnFeet = spawn->Transform.Position;
            playerModel = spawn->RenderModel.Asset;
        }
        std::optional<PlayerLocomotion> locomotion;
        if (playerVisual)
        {
            if (!playerConfig || !playerModel || !std::isfinite(playerVisual->Scale) || playerVisual->Scale <= 0.0F ||
                !std::isfinite(playerVisual->FeetOffsetY) || !std::isfinite(playerVisual->YawOffsetDegrees) ||
                !std::isfinite(playerVisual->BlendSeconds) || playerVisual->BlendSeconds < 0.0F ||
                !std::isfinite(playerVisual->TurnSpeedDegreesPerSecond) || playerVisual->TurnSpeedDegreesPerSecond <= 0.0F ||
                !std::isfinite(playerVisual->LandingLookAheadSeconds) || playerVisual->LandingLookAheadSeconds <= 0.0F ||
                !std::isfinite(playerVisual->MinLandingImpactSpeed) || playerVisual->MinLandingImpactSpeed <= 0.0F)
                throw std::runtime_error("Invalid animated player visual settings.");
            if (std::none_of(playerModel->Parts().begin(), playerModel->Parts().end(),
                    [](const auto& part) { return !part.Joints.empty(); }))
                throw std::runtime_error("The animated player model has no skinned meshes.");
            const auto required = [&](const std::string& name) { return RequirePlayerClip(*playerModel, name); };
            const auto optionalClip = [&](const std::string& name) -> std::optional<std::size_t> {
                if (name.empty()) return std::nullopt;
                return required(name);
            };
            const auto idle = required(playerVisual->IdleClip);
            const auto walk = required(playerVisual->WalkClip);
            const auto run = optionalClip(playerVisual->RunClip);
            const auto jump = optionalClip(playerVisual->JumpClip);
            const auto fall = optionalClip(playerVisual->FallClip);
            const auto prepare = optionalClip(playerVisual->LandPrepareClip);
            const auto land = optionalClip(playerVisual->LandClip);
            std::vector<std::size_t> distinct{idle, walk};
            for (const auto clip : {run, jump, fall, prepare, land})
                if (clip) distinct.push_back(*clip);
            std::sort(distinct.begin(), distinct.end());
            if (std::adjacent_find(distinct.begin(), distinct.end()) != distinct.end())
                throw std::runtime_error("Player movement states must use different clips.");
            if (spawn && spawn->Animator && spawn->Animator->StateMachine)
            {
                const auto& machine = *spawn->Animator->StateMachine;
                if (const auto error = ValidatePlayerGroundMachine(machine, *playerModel); !error.empty())
                    throw std::runtime_error(error);
                for (const auto& state : machine.States)
                {
                    const auto clip = FindPlayableAnimationClip(*playerModel, state.ClipName);
                    if (clip == jump || clip == fall || clip == prepare || clip == land)
                        if (clip) throw std::runtime_error("Ground state uses a clip reserved for airborne movement.");
                }
            }
            locomotion = PlayerLocomotion{idle, walk, run, jump, fall, idle,
                playerVisual->FeetOffsetY, playerVisual->YawOffsetDegrees,
                playerVisual->BlendSeconds, playerConfig->WalkSpeed, playerVisual->TurnSpeedDegreesPerSecond,
                spawn ? spawn->Transform.RotationDegrees.y : playerVisual->YawOffsetDegrees,
                false, prepare, land, playerVisual->LandingLookAheadSeconds, playerVisual->MinLandingImpactSpeed, {}};
        }

        // 2. 在局部变量中准备运行副本、物理和脚本。初始化失败时，C++ 按相反顺序回收它们。
        // 场景组件复制到运行副本；模型等只读资源仍通过 shared_ptr 共享。
        auto scene = std::make_unique<Scene>(editorScene);
        std::unique_ptr<PhysicsWorld> physics;
        std::vector<std::unique_ptr<NativeScript>> scripts;
        if (playerConfig || std::any_of(scene->Entities().begin(), scene->Entities().end(),
                [](const Entity& entity) { return entity.HasPhysics(); }))
            physics = std::make_unique<PhysicsWorld>(*scene);
        if (playerConfig)
            physics->CreatePlayer(*playerConfig);

        for (const auto& entity : scene->Entities())
        {
            // 现有原生脚本直接改 Transform，物理实体的姿态由刚体控制。
            if (!entity.NativeScript || entity.HasPhysics())
                continue;

            const auto& config = *entity.NativeScript;
            if (!config.IsValid())
                throw std::runtime_error("Invalid native script settings");

            auto script = createScript(*scene, entity.ID, config);
            if (!script)
                throw std::runtime_error("No factory for the scene's native script");
            scripts.push_back(std::move(script));
        }

        // 3. 先尝试复用副本里的 Player Start；没有它时才创建单独的显示实体。
        // 这个实体只负责显示，物理胶囊已在上面的 CreatePlayer 中创建。
        EntityID playerEntity = spawn ? spawn->ID : 0;
        if (spawn)
        {
            // 编辑器预览实体本身就是运行时玩家的显示对象，保留其材质和缩放。
            if (auto* pose = scene->FindTransform(playerEntity); pose && playerVisual)
                pose->Position.y += playerVisual->FeetOffsetY;
        }
        else if (playerConfig && playerModel)
        {
            TransformComponent pose;
            pose.Position = playerConfig->SpawnFeet;
            if (playerVisual)
            {
                pose.Position.y += playerVisual->FeetOffsetY;
                pose.RotationDegrees.y = playerVisual->YawOffsetDegrees;
                pose.Scale = glm::vec3(playerVisual->Scale);
            }
            playerEntity = scene->CreateEntity("Player", pose, std::move(playerModel));
        }

        // 取得 t=0 的动画姿势，让 Play 的第一帧就有可用于渲染的矩阵。
        std::unordered_map<EntityID, AnimationPlayer> players;
        std::unordered_map<EntityID, AnimationStateMachine> machines;
        auto animations = UpdateAnimationPlayers(*scene, players, machines, 0.0, playerEntity,
            locomotion ? locomotion->IdleClip : 0, 0.0, true, std::nullopt,
            locomotion ? std::optional{locomotion->GroundMoveSpeed} : std::nullopt);

        // 4. 准备完成后提交运行状态。移动 unique_ptr 不会搬动 Scene，脚本借用的场景引用仍有效。
        m_Scene = std::move(scene);
        m_PhysicsWorld = std::move(physics);
        m_Scripts = std::move(scripts);
        m_AnimationPlayers = std::move(players);
        m_AnimationStateMachines = std::move(machines);
        m_Animations = std::move(animations);
        m_PlayerEntity = playerEntity;
        m_PlayerLocomotion = locomotion;
        for (auto& script : m_Scripts)
            script->OnCreate();
    }

    std::optional<PlayerState> SceneRuntime::GetPlayerState() const
    {
        return m_PhysicsWorld ? m_PhysicsWorld->GetPlayerState() : std::nullopt;
    }

    bool SceneRuntime::SetAnimatorFloat(EntityID id, std::string_view name, float value)
    {
        if (id == m_PlayerEntity && name == PlayerMoveSpeedParameter) return false;
        const auto found = m_AnimationStateMachines.find(id);
        return found != m_AnimationStateMachines.end() && found->second.SetFloat(name, value);
    }

    std::optional<float> SceneRuntime::GetAnimatorFloat(EntityID id, std::string_view name) const
    {
        const auto found = m_AnimationStateMachines.find(id);
        if (found == m_AnimationStateMachines.end()) return std::nullopt;
        return found->second.GetFloat(name);
    }

    AnimationStateID SceneRuntime::CurrentAnimatorState(EntityID id) const
    {
        const auto found = m_AnimationStateMachines.find(id);
        return found == m_AnimationStateMachines.end() ? 0 : found->second.CurrentState();
    }

    bool SceneRuntime::AnimatorSuspended(EntityID id) const
    {
        const auto found = m_AnimationStateMachines.find(id);
        return found != m_AnimationStateMachines.end() && found->second.Suspended();
    }

    void SceneRuntime::SetPlayerVisualVisible(bool visible)
    {
        if (m_PlayerEntity)
        {
            if (auto* model = m_Scene->FindModel(m_PlayerEntity))
                model->Visible = visible;
        }
    }

    void SceneRuntime::Update(Timestep timestep, const PlayerInput& input)
    {
        if (!m_Scene) return;
        // 1. 脚本跟随应用帧更新；下方 Jolt 则有独立的固定物理节奏。
        for (auto& script : m_Scripts)
            script->OnUpdate(timestep);

        if (m_PhysicsWorld)
        {
            // 2. 攒够 1/60 秒就跑一个物理步；高帧率时可能零步，慢帧可以补多步。
            // 最多补八步；按空格的瞬时请求先缓存，在第一个实际执行的步里消费一次。
            m_PlayerJumpPending |= input.JumpPressed;
            constexpr double fixedStep = 1.0 / 60.0;
            constexpr int maxStepsPerFrame = 8;
            m_PhysicsAccumulator = std::min(
                m_PhysicsAccumulator + static_cast<double>(timestep.Seconds()),
                fixedStep * maxStepsPerFrame);
            // state 是步前，after 是步后。比较两者可以同时得到位移和离地/接地变化。
            auto state = m_PlayerEntity ? GetPlayerState() : std::nullopt;
            while (m_PhysicsAccumulator >= fixedStep)
            {
                const PlayerInput fixedInput{input.MoveDirection, std::exchange(m_PlayerJumpPending, false),
                    input.RunHeld};
                m_PhysicsWorld->Step(static_cast<float>(fixedStep), fixedInput);
                m_PhysicsAccumulator -= fixedStep;
                const auto after = m_PlayerEntity ? GetPlayerState() : std::nullopt;
                if (m_PlayerLocomotion && state && after)
                {
                    auto& locomotion = *m_PlayerLocomotion;
                    const glm::vec3 delta = after->Feet - state->Feet;
                    const float speed = std::hypot(delta.x, delta.z) / static_cast<float>(fixedStep);
                    locomotion.GroundMoveSpeed = speed;
                    // 按碰撞后的实际水平位移判断；不同的进入/退出阈值避免来回切换。
                    locomotion.Walking = after->Grounded && speed > (locomotion.Walking ? 0.08F : 0.15F);
                    const float verticalSpeed = delta.y / static_cast<float>(fixedStep);
                    // 预测只对这一步有效：先清掉旧值，找不到落脚点就自然回到 Fall。
                    locomotion.PredictedLandingSeconds.reset();
                    if (!after->Grounded)
                    {
                        locomotion.GroundAnimation = false;
                        locomotion.ActiveClip = verticalSpeed > 0.08F
                            ? locomotion.JumpClip.value_or(locomotion.IdleClip)
                            : locomotion.FallClip.value_or(locomotion.IdleClip);
                        if (verticalSpeed <= 0.08F && locomotion.LandPrepareClip)
                        {
                            // 物理查询只预估落点和时间，不会移动角色，也不会确认已经碰地。
                            const auto prediction = m_PhysicsWorld->PredictPlayerLanding(locomotion.LandingLookAheadSeconds);
                            if (prediction && prediction->DownwardSpeed >= locomotion.MinLandingImpactSpeed)
                            {
                                locomotion.ActiveClip = *locomotion.LandPrepareClip;
                                locomotion.PredictedLandingSeconds = prediction->Seconds;
                            }
                        }
                    }
                    else
                    {
                        // 真实的「上一步离地 → 这一步接地」才允许触发一次屈膝，
                        // 用 Jolt 提供的接触前相对速度过滤小落差。在地面播完 Land 后再回到移动循环。
                        const auto player = m_AnimationPlayers.find(m_PlayerEntity);
                        const bool landFinished = player != m_AnimationPlayers.end() &&
                            locomotion.LandClip == player->second.Playback().ClipIndex && player->second.Finished();
                        if (locomotion.LandClip && !state->Grounded &&
                            after->LandingImpactSpeed >= locomotion.MinLandingImpactSpeed)
                        {
                            locomotion.GroundAnimation = false;
                            locomotion.ActiveClip = *locomotion.LandClip;
                        }
                        else if (locomotion.LandClip != locomotion.ActiveClip || landFinished)
                        {
                            locomotion.GroundAnimation = true;
                            if (!locomotion.Walking)
                                locomotion.ActiveClip = locomotion.IdleClip;
                            else if (fixedInput.RunHeld && speed > locomotion.WalkSpeed + 0.08F)
                                locomotion.ActiveClip = locomotion.RunClip.value_or(locomotion.WalkClip);
                            else
                                locomotion.ActiveClip = locomotion.WalkClip;
                        }
                    }
                    // 用碰撞后的移动方向作为目标；停下来时保留目标，让显示模型继续转完。
                    if (locomotion.Walking)
                        locomotion.TargetYawDegrees =
                            glm::degrees(std::atan2(-delta.x, -delta.z)) + locomotion.YawOffsetDegrees;
                }
                state = after;
            }
            // 3. 把刚体和玩家位置写回运行副本。胶囊脚底给位置，转身只改显示模型的 Y 轴角度。
            m_PhysicsWorld->SyncTransforms(*m_Scene);
            if (state)
            {
                if (auto* pose = m_Scene->FindTransform(m_PlayerEntity))
                {
                    pose->Position = state->Feet;
                    if (m_PlayerLocomotion)
                    {
                        const auto& locomotion = *m_PlayerLocomotion;
                        pose->Position.y += locomotion.FeetOffsetY;
                        // 目标由固定物理步更新，显示角度每帧前进，越过 ±180° 时仍走最短路径。
                        auto& yaw = pose->RotationDegrees.y;
                        // 例如 +179° 到 -179° 的最短差是 +2°，再用「转速 × 帧时间」限制本帧转角。
                        const float delta = std::remainder(locomotion.TargetYawDegrees - yaw, 360.0F);
                        const float maxStep = locomotion.TurnSpeedDegreesPerSecond * std::max(0.0F, timestep.Seconds());
                        if (delta != 0.0F && maxStep > 0.0F)
                            yaw = std::remainder(yaw + std::clamp(delta, -maxStep, maxStep), 360.0F);
                    }
                }
            }
        }

        // 4. 物理步已选出目标片段；现在按应用帧时间推进动画。零物理步时继续使用上次选择。
        const auto playerClip = m_PlayerLocomotion ? m_PlayerLocomotion->ActiveClip : 0;
        double blendSeconds = m_PlayerLocomotion ? m_PlayerLocomotion->BlendSeconds : 0.0;
        bool loop = true;
        std::optional<float> prepareProgress;
        if (m_PlayerLocomotion)
        {
            const auto& locomotion = *m_PlayerLocomotion;
            loop = locomotion.JumpClip != playerClip && locomotion.LandPrepareClip != playerClip &&
                locomotion.LandClip != playerClip;
            if (locomotion.PredictedLandingSeconds)
                prepareProgress = std::clamp(
                    1.0F - *locomotion.PredictedLandingSeconds / locomotion.LandingLookAheadSeconds, 0.0F, 1.0F);
            const auto old = m_AnimationPlayers.find(m_PlayerEntity);
            const auto isAirClip = [&](std::size_t clip) {
                return locomotion.JumpClip == clip || locomotion.FallClip == clip ||
                    locomotion.LandPrepareClip == clip || locomotion.LandClip == clip;
            };
            // 每次进入空中相关过渡时锁定时长，后续帧沿用同一个分母。
            if (old != m_AnimationPlayers.end() && (isAirClip(playerClip) || isAirClip(old->second.Playback().ClipIndex)))
            {
                const double limit = locomotion.LandPrepareClip == playerClip ? 0.05 :
                    locomotion.LandClip == playerClip ? 0.04 : 0.09;
                blendSeconds = std::min(blendSeconds, limit);
            }
        }
        m_Animations = UpdateAnimationPlayers(*m_Scene, m_AnimationPlayers, m_AnimationStateMachines, timestep.Seconds(),
            m_PlayerEntity, playerClip, blendSeconds, loop, prepareProgress,
            m_PlayerLocomotion ? std::optional{m_PlayerLocomotion->GroundMoveSpeed} : std::nullopt,
            !m_PlayerLocomotion || m_PlayerLocomotion->GroundAnimation);
    }

    void SceneRuntime::Stop() noexcept
    {
        // 逆序通知脚本销毁。此时运行副本还活着，OnDestroy 仍能按 ID 查询实体。
        for (auto it = m_Scripts.rbegin(); it != m_Scripts.rend(); ++it)
            (*it)->OnDestroy();
        m_Scripts.clear();
        m_AnimationPlayers.clear();
        m_AnimationStateMachines.clear();
        m_Animations.clear();
        m_PhysicsWorld.reset();
        // 清掉剩余物理时间、输入和角色状态，下一次 Play 必须从编辑场景重新开始。
        m_PhysicsAccumulator = 0.0;
        m_PlayerJumpPending = false;
        m_PlayerEntity = 0;
        m_PlayerLocomotion.reset();
        m_Scene.reset();
    }

} // namespace MyEngine
