// 文件职责：校验动画状态机配置、解析索引，并根据条件向原有 AnimationPlayer 发切换指令。
#include <MyEngine/Animation/AnimationStateMachine.h>
#include <MyEngine/Animation/AnimationPlayer.h>
#include <MyEngine/Renderer/Model.h>

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>

namespace MyEngine {
namespace {
    auto FindState(const AnimationStateMachineDefinition& definition, AnimationStateID id)
    {
        return std::find_if(definition.States.begin(), definition.States.end(),
            [id](const auto& state) { return state.ID == id; });
    }

    auto FindParameter(const AnimationStateMachineDefinition& definition, std::string_view name)
    {
        return std::find_if(definition.Parameters.begin(), definition.Parameters.end(),
            [name](const auto& parameter) { return parameter.Name == name; });
    }
}

    std::optional<std::size_t> FindPlayableAnimationClip(const Model& model, std::string_view name)
    {
        if (name.empty()) return std::nullopt;
        const auto& clips = model.Clips();
        const auto found = std::find_if(clips.begin(), clips.end(), [name](const auto& clip) {
            return clip.Name == name && std::isfinite(clip.Duration) && clip.Duration > 0.0;
        });
        if (found == clips.end()) return std::nullopt;
        return static_cast<std::size_t>(found - clips.begin());
    }

    std::string ValidateAnimationStateMachine(const AnimationStateMachineDefinition& definition, const Model& model)
    {
        if (definition.States.empty() || definition.States.size() > definition.MaxStates ||
            definition.Parameters.size() > definition.MaxParameters ||
            definition.Transitions.size() > definition.MaxTransitions)
            return "Invalid state, parameter, or transition count.";

        std::unordered_set<AnimationStateID> ids;
        for (const auto& state : definition.States)
        {
            if (state.ID <= 0 || !ids.insert(state.ID).second || state.Name.empty())
                return "Every state needs a unique positive ID and a nonempty name.";
            if (!FindPlayableAnimationClip(model, state.ClipName))
                return "State '" + state.Name + "' has no playable clip '" + state.ClipName + "'.";
            if (!std::isfinite(state.PlaybackSpeed) || state.PlaybackSpeed <= 0.0F)
                return "State '" + state.Name + "' needs a finite positive playback speed.";
        }
        if (!ids.contains(definition.InitialState)) return "Select a valid initial state.";

        std::unordered_set<std::string_view> names;
        for (const auto& parameter : definition.Parameters)
            if (parameter.Name.empty() || !names.insert(parameter.Name).second || !std::isfinite(parameter.DefaultValue))
                return "Float parameters need unique nonempty names and finite defaults.";

        for (const auto& rule : definition.Transitions)
        {
            const auto from = FindState(definition, rule.From);
            const auto to = FindState(definition, rule.To);
            if (from == definition.States.end() || to == definition.States.end())
                return "A transition refers to a missing state.";
            if (from == to || from->ClipName == to->ClipName)
                return "Transitions require two different states with different clips.";
            if (!std::isfinite(rule.BlendSeconds) || rule.BlendSeconds < 0.0F || !std::isfinite(rule.Threshold))
                return "Transition blend time and threshold must be finite; blend time cannot be negative.";
            switch (rule.Condition)
            {
            case AnimationCondition::OnFinished:
                if (from->Loop) return "On Finished requires a non-looping source state.";
                break;
            case AnimationCondition::GreaterEqual:
            case AnimationCondition::Less:
                if (!names.contains(rule.Parameter)) return "A transition refers to a missing float parameter.";
                break;
            default:
                return "Unknown transition condition.";
            }
        }
        return {};
    }

    bool AnimationStateMachine::Start(const AnimationStateMachineDefinition& definition, AnimationPlayer& player)
    {
        const auto& asset = player.Playback().Asset;
        if (!asset || !ValidateAnimationStateMachine(definition, *asset).empty()) return false;
        m_Definition = definition;
        m_Suspended = false;
        m_Model = asset.get();
        m_Current = static_cast<std::size_t>(FindState(definition, definition.InitialState) - definition.States.begin());
        m_States.clear();
        m_States.reserve(definition.States.size());
        for (const auto& state : definition.States)
            m_States.push_back({*FindPlayableAnimationClip(*asset, state.ClipName), {}});
        m_Values.clear();
        m_Values.reserve(definition.Parameters.size());
        for (const auto& parameter : definition.Parameters)
            m_Values.push_back(parameter.DefaultValue);
        for (const auto& rule : definition.Transitions)
        {
            const auto source = static_cast<std::size_t>(FindState(definition, rule.From) - definition.States.begin());
            const auto target = static_cast<std::size_t>(FindState(definition, rule.To) - definition.States.begin());
            const auto parameter = static_cast<std::size_t>(
                FindParameter(definition, rule.Parameter) - definition.Parameters.begin());
            m_States[source].Outgoing.push_back({target, parameter, rule.Condition, rule.Threshold, rule.BlendSeconds});
        }
        player.Play(m_States[m_Current].Clip, definition.States[m_Current].Loop);
        player.Seek(0.0);
        player.Update(0.0, std::nullopt, definition.States[m_Current].PlaybackSpeed);
        return true;
    }

    bool AnimationStateMachine::Matches(const AnimationStateMachineDefinition& definition, const Model* model) const
    {
        return m_Model && m_Model == model && m_Definition == definition;
    }

    void AnimationStateMachine::Update(AnimationPlayer& player, double deltaSeconds)
    {
        if (!m_Model || m_Suspended || player.Playback().Asset.get() != m_Model) return;
        player.Update(deltaSeconds, std::nullopt, m_Definition.States[m_Current].PlaybackSpeed);
        if (const auto* rule = SelectTransition(player.Finished()))
        {
            m_Current = rule->Target;
            PlayCurrent(player, rule->BlendSeconds);
        }
    }

    const AnimationStateMachine::Transition* AnimationStateMachine::SelectTransition(bool finished) const
    {
        for (const auto& rule : m_States[m_Current].Outgoing)
        {
            const bool matches = rule.Condition == AnimationCondition::OnFinished ? finished
                : rule.Condition == AnimationCondition::GreaterEqual ? m_Values[rule.Parameter] >= rule.Threshold
                : m_Values[rule.Parameter] < rule.Threshold;
            if (matches) return &rule; // 第一条匹配规则优先。
        }
        return nullptr;
    }

    void AnimationStateMachine::PlayCurrent(AnimationPlayer& player, double blendSeconds)
    {
        const auto& state = m_Definition.States[m_Current];
        player.Play(m_States[m_Current].Clip, state.Loop, blendSeconds);
        player.Update(0.0, std::nullopt, state.PlaybackSpeed);
    }

    void AnimationStateMachine::Resume(AnimationPlayer& player, double blendLimit)
    {
        if (!m_Suspended || !m_Model || player.Playback().Asset.get() != m_Model) return;
        m_Suspended = false;
        // Land 播完不代表上次地面动作播完，只检查当前参数。
        if (const auto* rule = SelectTransition(false))
        {
            m_Current = rule->Target;
            blendLimit = std::min(blendLimit, static_cast<double>(rule->BlendSeconds));
        }
        PlayCurrent(player, blendLimit);
    }

    std::string ValidatePlayerGroundMachine(const AnimationStateMachineDefinition& definition, const Model& model)
    {
        if (auto error = ValidateAnimationStateMachine(definition, model); !error.empty()) return error;
        if (FindParameter(definition, PlayerMoveSpeedParameter) == definition.Parameters.end())
            return "Player ground rules require the physics-driven MoveSpeed parameter.";
        for (const auto& state : definition.States)
            if (state.ClipName == "Jump" || state.ClipName == "Fall" || state.ClipName == "LandPrepare" ||
                state.ClipName == "Land")
                return "Airborne and landing clips cannot be used in the player ground graph.";
        return {};
    }

    AnimationStateMachineDefinition MakePlayerGroundMachine(const Model& model)
    {
        AnimationStateMachineDefinition graph;
        if (!FindPlayableAnimationClip(model, "Idle") || !FindPlayableAnimationClip(model, "Walk")) return graph;
        graph.InitialState = 1;
        graph.States = {{1, "Idle", "Idle"}, {2, "Walk", "Walk"}};
        graph.Parameters = {{std::string(PlayerMoveSpeedParameter), 0.0F}};
        const auto add = [&](int from, int to, AnimationCondition condition, float threshold) {
            graph.Transitions.push_back({from, to, condition, std::string(PlayerMoveSpeedParameter), threshold, 0.18F});
        };
        if (FindPlayableAnimationClip(model, "Run"))
        {
            graph.States.push_back({3, "Run", "Run"});
            add(1, 3, AnimationCondition::GreaterEqual, 4.5F);
            add(2, 3, AnimationCondition::GreaterEqual, 4.5F);
            add(3, 1, AnimationCondition::Less, 0.08F);
            add(3, 2, AnimationCondition::Less, 4.2F);
        }
        add(1, 2, AnimationCondition::GreaterEqual, 0.15F);
        add(2, 1, AnimationCondition::Less, 0.08F);
        return graph;
    }

    bool AnimationStateMachine::SetFloat(std::string_view name, float value)
    {
        const auto parameter = FindParameter(m_Definition, name);
        if (parameter == m_Definition.Parameters.end() || !std::isfinite(value)) return false;
        m_Values[parameter - m_Definition.Parameters.begin()] = value;
        return true;
    }

    std::optional<float> AnimationStateMachine::GetFloat(std::string_view name) const
    {
        const auto parameter = FindParameter(m_Definition, name);
        if (parameter == m_Definition.Parameters.end()) return std::nullopt;
        return m_Values[parameter - m_Definition.Parameters.begin()];
    }
}
