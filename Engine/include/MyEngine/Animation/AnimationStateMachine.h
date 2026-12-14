// 文件职责：定义可保存的状态、参数及切换规则，以及每实体独立的状态机实例。
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace MyEngine {
    class Model;
    class AnimationPlayer;

    using AnimationStateID = int; // 正数是稳定 ID；0 表示未选择。

    struct AnimationState
    {
        AnimationStateID ID = 0;
        std::string Name;
        std::string ClipName;
        bool Loop = true;
        float PlaybackSpeed = 1.0F;
        bool operator==(const AnimationState&) const = default;
    };

    struct AnimationFloatParameter
    {
        std::string Name;
        float DefaultValue = 0.0F;
        bool operator==(const AnimationFloatParameter&) const = default;
    };

    enum class AnimationCondition { OnFinished, GreaterEqual, Less };

    struct AnimationStateTransition
    {
        AnimationStateID From = 0;
        AnimationStateID To = 0;
        AnimationCondition Condition = AnimationCondition::OnFinished;
        std::string Parameter;
        float Threshold = 0.0F;
        float BlendSeconds = 0.18F;
        bool operator==(const AnimationStateTransition&) const = default;
    };

    struct AnimationStateMachineDefinition
    {
        static constexpr std::size_t MaxStates = 64;
        static constexpr std::size_t MaxParameters = 64;
        static constexpr std::size_t MaxTransitions = 256;
        AnimationStateID InitialState = 0;
        std::vector<AnimationState> States;
        std::vector<AnimationFloatParameter> Parameters;
        std::vector<AnimationStateTransition> Transitions; // 顺序即优先级。
        bool operator==(const AnimationStateMachineDefinition&) const = default;
    };

    [[nodiscard]] std::optional<std::size_t> FindPlayableAnimationClip(const Model& model, std::string_view name);
    // 空字符串表示校验通过，非空说明哪项配置需要修正。
    [[nodiscard]] std::string ValidateAnimationStateMachine(const AnimationStateMachineDefinition& definition,
        const Model& model);
    inline constexpr std::string_view PlayerMoveSpeedParameter = "MoveSpeed";
    [[nodiscard]] std::string ValidatePlayerGroundMachine(const AnimationStateMachineDefinition& definition,
        const Model& model);
    [[nodiscard]] AnimationStateMachineDefinition MakePlayerGroundMachine(const Model& model);

    class AnimationStateMachine final
    {
    public:
        // 首次建立或配置改变时解析资源，进入初始状态；不在这一帧检查出边。
        bool Start(const AnimationStateMachineDefinition& definition, AnimationPlayer& player);
        [[nodiscard]] bool Matches(const AnimationStateMachineDefinition& definition, const Model* model) const;
        void Update(AnimationPlayer& player, double deltaSeconds);
        // 空中逻辑借用同一个播放器，返回地面时先按物理参数判定，再恢复播放。
        void Suspend() { m_Suspended = true; }
        [[nodiscard]] bool Suspended() const { return m_Suspended; }
        void Resume(AnimationPlayer& player, double blendLimit);
        bool SetFloat(std::string_view name, float value);
        [[nodiscard]] std::optional<float> GetFloat(std::string_view name) const;
        [[nodiscard]] AnimationStateID CurrentState() const { return m_Model ? m_Definition.States[m_Current].ID : 0; }

    private:
        struct Transition
        {
            std::size_t Target;
            std::size_t Parameter; // OnFinished 时不使用。
            AnimationCondition Condition;
            float Threshold;
            float BlendSeconds;
        };
        struct State
        {
            std::size_t Clip;
            std::vector<Transition> Outgoing;
        };
        [[nodiscard]] const Transition* SelectTransition(bool finished) const;
        void PlayCurrent(AnimationPlayer& player, double blendSeconds);

        AnimationStateMachineDefinition m_Definition;
        const Model* m_Model = nullptr; // 由对应 AnimationPlayer 持有。
        std::vector<State> m_States;
        std::vector<float> m_Values;
        std::size_t m_Current = 0;
        bool m_Suspended = false;
    };
}
