// 文件职责：声明 Play 与 Stop 对应的运行时场景管理器。
// 拥有编辑场景的运行副本、脚本实例和物理世界，并以固定物理步长推进模拟。
// 可以把它理解为「调度器」：PhysicsWorld 决定人物在哪儿，SceneRuntime 决定播什么，
// Animator 计算骨骼姿势。Sandbox 负责把输入交进来，再把场景和姿势交给渲染器。

#pragma once

#include <MyEngine/Animation/AnimationPlayer.h>
#include <MyEngine/Core/Timestep.h>
#include <MyEngine/Physics/PlayerController.h>
#include <MyEngine/Scene/Scene.h>

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>

namespace MyEngine {

    class NativeScript;
    class PhysicsWorld;

    // 只调整玩家的显示模型，不改变物理角色或相机的参数。
    struct PlayerVisualSettings
    {
        // Scale 用于没有 Player Start 时创建的显示模型；有 Player Start 时沿用其编辑器缩放。
        float Scale = 1.0F;
        float FeetOffsetY = 0.0F; // 模型原点相对物理脚底的竖直偏移，不移动胶囊。
        float YawOffsetDegrees = 0.0F; // 相对引擎采用的 -Z 正面方向的修正。
        // 片段名必须与模型资源中的名字一致。启用动画时，Idle 和 Walk 必须存在。
        std::string IdleClip = "Idle";
        std::string WalkClip = "Walk";
        float BlendSeconds = 0.18F; // 设为 0 可直接切换片段。
        // 空名称表示不启用对应片段，兼容只有 Idle/Walk 的旧资产。
        std::string RunClip;
        std::string JumpClip;
        std::string FallClip;
        float TurnSpeedDegreesPerSecond = 540.0F; // 显示模型的最大转速，不影响物理移动。
        // 两者职责不同：预测到快碰地时准备伸腿；真实接地且冲击够大时才屈膝。
        std::string LandPrepareClip;
        std::string LandClip;
        float LandingLookAheadSeconds = 0.15F; // 物理向前预测的时间窗口，不是动画片段的长度。
        float MinLandingImpactSpeed = 2.5F; // m/s，过滤贴地抖动和矮台阶。
    };

    class SceneRuntime final
    {
    public:
        // 引擎不依赖 Sandbox 的实际脚本类型，由调用者根据组件配置创建脚本实例。
        using ScriptFactory = std::function<std::unique_ptr<NativeScript>(
            Scene&, EntityID, const NativeScriptComponent&)>;

        SceneRuntime();
        ~SceneRuntime();
        SceneRuntime(const SceneRuntime&) = delete;
        SceneRuntime& operator=(const SceneRuntime&) = delete;

        // 复制编辑场景，按需建立物理世界，再创建脚本和初始动画姿势。
        // 不传 player 就不创建角色控制器；若有 Player Start，用它的位置和模型作为玩家起点。
        void Start(const Scene& editorScene, const ScriptFactory& createScript,
            const std::optional<PlayerSettings>& player = std::nullopt,
            std::shared_ptr<const Model> playerModel = {},
            const std::optional<PlayerVisualSettings>& playerVisual = std::nullopt);
        // 由 Sandbox 每个应用帧调用：更新脚本 → 推进 0～多次物理步 → 同步变换 → 采样动画。
        void Update(Timestep timestep, const PlayerInput& input = {});
        // 读取物理胶囊状态，例如相机可以跟随 Feet；没有玩家时返回空。
        [[nodiscard]] std::optional<PlayerState> GetPlayerState() const;
        // 第一人称可隐藏人物模型；胶囊、输入和动画时钟不受影响。
        void SetPlayerVisualVisible(bool visible);
        // 只改本次 Play 的参数，不修改编辑器默认值。
        bool SetAnimatorFloat(EntityID id, std::string_view name, float value);
        [[nodiscard]] std::optional<float> GetAnimatorFloat(EntityID id, std::string_view name) const;
        [[nodiscard]] AnimationStateID CurrentAnimatorState(EntityID id) const;
        [[nodiscard]] bool AnimatorSuspended(EntityID id) const;
        // 调用脚本销毁钩子并丢弃运行副本，不把运行中的变换写回编辑场景。
        void Stop() noexcept;

        // 借用运行时副本，Stop 后失效；空指针表示当前未运行。
        [[nodiscard]] const Scene* ActiveScene() const { return m_Scene.get(); }
        // 本帧按实体保存的播放记录。渲染快照读取最终蒙皮姿势，不参与选择动画。
        [[nodiscard]] const std::unordered_map<EntityID, AnimationPlayback>& Animations() const { return m_Animations; }

    private:
        // 一次 Play 的玩家动画状态。配置用名字，启动时查出片段索引，以后不必逐帧比字符串。
        struct PlayerLocomotion
        {
            std::size_t IdleClip = 0;
            std::size_t WalkClip = 0;
            std::optional<std::size_t> RunClip;
            std::optional<std::size_t> JumpClip;
            std::optional<std::size_t> FallClip;
            std::size_t ActiveClip = 0; // 当前想播的片段；过渡中画面还可能混有旧姿势。
            float FeetOffsetY;
            float YawOffsetDegrees;
            float BlendSeconds;
            float WalkSpeed;
            float TurnSpeedDegreesPerSecond;
            float TargetYawDegrees; // 物理步算出的目标朝向，不是这一帧已经转到的角度。
            bool Walking = false; // 表示接地且正在移动，包含 Walk 和 Run。
            std::optional<std::size_t> LandPrepareClip;
            std::optional<std::size_t> LandClip;
            float LandingLookAheadSeconds = 0.15F;
            float MinLandingImpactSpeed = 2.5F;
            std::optional<float> PredictedLandingSeconds; // 最近一次物理步估计的剩余时间。
            float GroundMoveSpeed = 0.0F;
            bool GroundAnimation = true;
        };

        std::unique_ptr<Scene> m_Scene;
        std::unique_ptr<PhysicsWorld> m_PhysicsWorld;
        std::vector<std::unique_ptr<NativeScript>> m_Scripts;
        // 播放器持有持续状态，另导出本帧记录给现有的渲染快照接口。
        std::unordered_map<EntityID, AnimationPlayer> m_AnimationPlayers;
        std::unordered_map<EntityID, AnimationStateMachine> m_AnimationStateMachines;
        std::unordered_map<EntityID, AnimationPlayback> m_Animations;
        EntityID m_PlayerEntity = 0; // 运行副本中的显示实体。0 表示没有可绑定的玩家模型。
        std::optional<PlayerLocomotion> m_PlayerLocomotion;
        double m_PhysicsAccumulator = 0.0; // 累计了多少尚未模拟的时间，单位秒。
        bool m_PlayerJumpPending = false; // 把按下空格的瞬时请求保留到下一次物理步。
    };

} // namespace MyEngine
