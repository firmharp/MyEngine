// 文件职责：在 Inspector 中编辑动画状态、参数和切换规则；Play 中可调试参数。
#include "AnimatorInspector.h"
#include "EditorDockspace.h"
#include <MyEngine/Renderer/Model.h>
#include <MyEngine/Scene/SceneRuntime.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <utility>

namespace Sandbox {
namespace {
    using namespace MyEngine;

    bool EditName(const char* label, std::string& name)
    {
        std::vector<char> buffer(std::max<std::size_t>(256, name.size() + 32), '\0');
        std::copy(name.begin(), name.end(), buffer.begin());
        if (!ImGui::InputText(label, buffer.data(), buffer.size())) return false;
        name = buffer.data();
        return true;
    }

    std::string StateLabel(const AnimationStateMachineDefinition& machine, AnimationStateID id)
    {
        const auto item = std::find_if(machine.States.begin(), machine.States.end(),
            [id](const auto& state) { return state.ID == id; });
        return item == machine.States.end() ? "(select a state)"
            : item->Name + " [" + std::to_string(id) + "]";
    }

    void ChooseState(const char* label, const AnimationStateMachineDefinition& machine, AnimationStateID& id)
    {
        if (!ImGui::BeginCombo(label, StateLabel(machine, id).c_str())) return;
        for (const auto& state : machine.States)
        {
            ImGui::PushID(state.ID);
            if (ImGui::Selectable(StateLabel(machine, state.ID).c_str(), state.ID == id)) id = state.ID;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }

    bool IsPlayableClip(const AnimationClip& clip)
    {
        return !clip.Name.empty() && std::isfinite(clip.Duration) && clip.Duration > 0.0;
    }

    bool IsAirClip(std::string_view name)
    {
        return name == "Jump" || name == "Fall" || name == "LandPrepare" || name == "Land";
    }

    void ChooseClip(const Model& model, std::string& name, bool ground)
    {
        if (!ImGui::BeginCombo("Clip", name.empty() ? "(select a clip)" : name.c_str())) return;
        for (std::size_t i = 0; i < model.Clips().size(); ++i)
        {
            const auto& clip = model.Clips()[i];
            if (!IsPlayableClip(clip) || (ground && IsAirClip(clip.Name)) ||
                FindPlayableAnimationClip(model, clip.Name) != i) continue;
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(clip.Name.c_str(), name == clip.Name)) name = clip.Name;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }

    void EditClip(const Model& model, std::string& name, bool& loop, float& speed, bool ground = false)
    {
        ChooseClip(model, name, ground);
        ImGui::Checkbox("Loop", &loop);
        ImGui::DragFloat("Playback Speed", &speed, 0.05F, 0.01F, 16.0F, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
    }

    void EditState(AnimationState& state, const Model& model, bool ground)
    {
        EditName("Name", state.Name);
        EditClip(model, state.ClipName, state.Loop, state.PlaybackSpeed, ground);
    }

    void DrawStates(AnimationStateMachineDefinition& machine, const Model& model, const std::string& defaultClip,
        bool ground)
    {
        if (!ImGui::CollapsingHeader("States", ImGuiTreeNodeFlags_DefaultOpen)) return;
        ChooseState("Initial State", machine, machine.InitialState);
        for (std::size_t i = 0; i < machine.States.size(); ++i)
        {
            auto& state = machine.States[i];
            ImGui::PushID(state.ID);
            bool remove = false;
            if (ImGui::TreeNodeEx("State", 0, "%s [%d]", state.Name.c_str(), state.ID))
            {
                EditState(state, model, ground);
                remove = ImGui::Button("Delete State");
                ImGui::TreePop();
            }
            ImGui::PopID();
            if (remove)
            {
                const auto id = state.ID;
                std::erase_if(machine.Transitions, [id](const auto& rule) { return rule.From == id || rule.To == id; });
                if (machine.InitialState == id) machine.InitialState = 0;
                machine.States.erase(machine.States.begin() + i);
                break;
            }
        }
        ImGui::BeginDisabled(machine.States.size() >= machine.MaxStates);
        if (ImGui::Button("Add State"))
        {
            AnimationStateID id = 1;
            while (std::any_of(machine.States.begin(), machine.States.end(),
                [id](const auto& state) { return state.ID == id; })) ++id;
            machine.States.push_back({id, "State " + std::to_string(id), defaultClip});
            if (machine.States.size() == 1) machine.InitialState = id;
        }
        ImGui::EndDisabled();
    }

    void DrawParameters(AnimationStateMachineDefinition& machine, bool ground)
    {
        if (!ImGui::CollapsingHeader("Parameters")) return;
        for (std::size_t i = 0; i < machine.Parameters.size(); ++i)
        {
            auto& parameter = machine.Parameters[i];
            ImGui::PushID(static_cast<int>(i));
            if (ground && parameter.Name == PlayerMoveSpeedParameter)
            {
                ImGui::TextUnformatted("MoveSpeed (m/s, driven by physics)");
                ImGui::PopID();
                continue;
            }
            const auto oldName = parameter.Name;
            if (EditName("Parameter", parameter.Name))
                for (auto& rule : machine.Transitions)
                    if (rule.Parameter == oldName) rule.Parameter = parameter.Name;
            ImGui::DragFloat("Default", &parameter.DefaultValue, 0.05F);
            const bool remove = ImGui::Button("Delete Parameter");
            ImGui::PopID();
            if (remove)
            {
                std::erase_if(machine.Transitions, [&](const auto& rule) {
                    return rule.Condition != AnimationCondition::OnFinished && rule.Parameter == parameter.Name;
                });
                machine.Parameters.erase(machine.Parameters.begin() + i);
                break;
            }
        }
        ImGui::BeginDisabled(machine.Parameters.size() >= machine.MaxParameters);
        if (ImGui::Button("Add Float Parameter"))
        {
            auto name = std::string("Speed");
            for (int n = 2; std::any_of(machine.Parameters.begin(), machine.Parameters.end(),
                [&](const auto& parameter) { return parameter.Name == name; }); ++n)
                name = "Speed " + std::to_string(n);
            machine.Parameters.push_back({std::move(name), 0.0F});
        }
        ImGui::EndDisabled();
    }

    void EditRule(AnimationStateTransition& rule, const AnimationStateMachineDefinition& machine)
    {
        ChooseState("From", machine, rule.From);
        ChooseState("To", machine, rule.To);
        int condition = static_cast<int>(rule.Condition);
        if (ImGui::Combo("Condition", &condition, "On Finished\0Float >= threshold\0Float < threshold\0"))
        {
            rule.Condition = static_cast<AnimationCondition>(condition);
            if (rule.Parameter.empty() && !machine.Parameters.empty()) rule.Parameter = machine.Parameters.front().Name;
        }
        if (rule.Condition != AnimationCondition::OnFinished)
        {
            if (ImGui::BeginCombo("Parameter", rule.Parameter.c_str()))
            {
                for (std::size_t p = 0; p < machine.Parameters.size(); ++p)
                {
                    const auto& parameter = machine.Parameters[p];
                    ImGui::PushID(static_cast<int>(p));
                    if (ImGui::Selectable(parameter.Name.c_str(), parameter.Name == rule.Parameter))
                        rule.Parameter = parameter.Name;
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            ImGui::DragFloat("Threshold", &rule.Threshold, 0.05F);
        }
        ImGui::DragFloat("Blend Seconds", &rule.BlendSeconds, 0.01F, 0.0F, 30.0F,
            "%.2f s", ImGuiSliderFlags_AlwaysClamp);
    }

    bool DrawTransitions(AnimationStateMachineDefinition& machine)
    {
        if (!ImGui::CollapsingHeader("Transitions", ImGuiTreeNodeFlags_DefaultOpen)) return false;
        bool reordered = false;
        ImGui::TextWrapped("First matching rule wins. On Finished requires Loop off in the source state.");
        for (std::size_t i = 0; i < machine.Transitions.size(); ++i)
        {
            auto& rule = machine.Transitions[i];
            ImGui::PushID(static_cast<int>(i));
            int operation = 0;
            if (ImGui::TreeNodeEx("Rule", 0, "%s -> %s", StateLabel(machine, rule.From).c_str(),
                StateLabel(machine, rule.To).c_str()))
            {
                EditRule(rule, machine);
                ImGui::BeginDisabled(i == 0);
                if (ImGui::Button("Move Up")) operation = -1;
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled(i + 1 == machine.Transitions.size());
                if (ImGui::Button("Move Down")) operation = 1;
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Delete Rule")) operation = 2;
                ImGui::TreePop();
            }
            ImGui::PopID();
            if (operation == 0) continue;
            if (operation == 2) machine.Transitions.erase(machine.Transitions.begin() + i);
            else std::swap(rule, machine.Transitions[operation < 0 ? i - 1 : i + 1]);
            reordered = true;
            break;
        }
        ImGui::BeginDisabled(machine.States.size() < 2 || machine.Transitions.size() >= machine.MaxTransitions);
        if (ImGui::Button("Add Transition"))
            machine.Transitions.push_back({machine.States[0].ID, machine.States[1].ID});
        ImGui::EndDisabled();
        return reordered;
    }
}

    void AnimatorInspector::SelectEntity(EntityID id)
    {
        if (m_Entity == id) return;
        m_Entity = id;
        m_Draft.reset();
        m_Error.clear();
        m_SelectedNode = m_DragNode = m_LinkFrom = 0;
        m_SelectedRule.reset();
        m_Pan = {0.0F, 0.0F};
        m_Zoom = 1.0F;
    }

    void AnimatorInspector::Reset()
    {
        SelectEntity(0);
        m_NodePositions.clear();
    }

    void AnimatorInspector::Apply(Scene& scene, const Model& model, bool isPlayerSpawn)
    {
        if (!m_Draft) return;
        const auto& draft = *m_Draft;
        if (draft.StateMachine)
            m_Error = isPlayerSpawn ? ValidatePlayerGroundMachine(*draft.StateMachine, model)
                                    : ValidateAnimationStateMachine(*draft.StateMachine, model);
        else
            m_Error = draft.ResolveClip(model) ? "" : "Select a playable clip and a finite positive speed.";
        if (m_Error.empty() && !scene.SetAnimator(m_Entity, draft)) m_Error = "Could not apply this Animator.";
    }

    void AnimatorInspector::Draw(Scene& scene, EntityID id, const Model& model, bool isPlayerSpawn)
    {
        SelectEntity(id);
        ImGui::Separator();
        ImGui::TextUnformatted(isPlayerSpawn ? "Animator / Ground State Machine" : "Animator");
        if (isPlayerSpawn)
            ImGui::TextWrapped("MoveSpeed comes from physics. Airborne and landing animations override this graph.");
        const auto first = std::find_if(model.Clips().begin(), model.Clips().end(), [&](const auto& clip) {
            return IsPlayableClip(clip) && (!isPlayerSpawn || !IsAirClip(clip.Name));
        });
        const auto* current = scene.FindAnimator(id);
        if (!current)
        {
            if (isPlayerSpawn)
            {
                if (ImGui::Button("Add Ground State Machine"))
                {
                    auto machine = MakePlayerGroundMachine(model);
                    m_Error = ValidatePlayerGroundMachine(machine, model);
                    if (m_Error.empty())
                        scene.SetAnimator(id, AnimatorComponent{.StateMachine = std::move(machine)});
                }
                if (!m_Error.empty()) ImGui::TextWrapped("%s", m_Error.c_str());
            }
            else if (first == model.Clips().end())
                ImGui::TextDisabled("This model has no playable clips.");
            else if (ImGui::Button("Add Animator"))
                scene.SetAnimator(id, AnimatorComponent{.ClipName = first->Name});
            return;
        }
        if (!m_Draft) m_Draft = *current;
        auto& draft = *m_Draft;
        int mode = draft.StateMachine ? 1 : 0;
        if (!isPlayerSpawn && ImGui::Combo("Mode", &mode, "Single Clip\0State Machine\0"))
        {
            if (mode == 1)
            {
                auto& machine = draft.StateMachine.emplace();
                machine.InitialState = 1;
                machine.States.push_back({1, "Entry", draft.ClipName, draft.Loop, draft.PlaybackSpeed});
            }
            else
            {
                if (draft.StateMachine)
                {
                    const auto& machine = *draft.StateMachine;
                    const auto entry = std::find_if(machine.States.begin(), machine.States.end(),
                        [&](const auto& state) { return state.ID == machine.InitialState; });
                    if (entry != machine.States.end())
                    {
                        draft.ClipName = entry->ClipName;
                        draft.Loop = entry->Loop;
                        draft.PlaybackSpeed = entry->PlaybackSpeed;
                    }
                }
                draft.StateMachine.reset();
            }
            m_Error.clear();
            m_SelectedRule.reset();
            m_SelectedNode = m_DragNode = m_LinkFrom = 0;
        }
        if (draft.StateMachine)
        {
            auto& machine = *draft.StateMachine;
            if (ImGui::Button("Open Animator Graph")) OpenGraph();
            const auto before = machine.Transitions.size();
            DrawStates(machine, model, first == model.Clips().end() ? std::string{} : first->Name, isPlayerSpawn);
            DrawParameters(machine, isPlayerSpawn);
            if (DrawTransitions(machine) || before != machine.Transitions.size()) m_SelectedRule.reset();
        }
        else EditClip(model, draft.ClipName, draft.Loop, draft.PlaybackSpeed);

        if (ImGui::Button("Apply")) Apply(scene, model, isPlayerSpawn);
        ImGui::SameLine();
        if (ImGui::Button("Revert")) { SelectEntity(0); SelectEntity(id); }
        ImGui::SameLine();
        if (ImGui::Button("Remove Animator")) { scene.SetAnimator(id, std::nullopt); SelectEntity(0); }
        if (!m_Error.empty()) ImGui::TextWrapped("%s", m_Error.c_str());
    }

    void AnimatorInspector::DrawRuntime(SceneRuntime& runtime, EntityID id)
    {
        const auto* scene = runtime.ActiveScene();
        const auto* component = scene ? scene->FindAnimator(id) : nullptr;
        if (!component || !component->StateMachine) return;
        const auto& machine = *component->StateMachine;
        ImGui::Separator();
        if (ImGui::Button("Open Live Animator Graph")) OpenGraph();
        ImGui::Text("Running state: %s", StateLabel(machine, runtime.CurrentAnimatorState(id)).c_str());
        if (runtime.AnimatorSuspended(id)) ImGui::TextUnformatted("Ground graph suspended: airborne / landing.");
        if (const auto found = runtime.Animations().find(id); found != runtime.Animations().end())
        {
            const auto& playback = found->second;
            ImGui::Text("Clip: %s", playback.Asset->Clips()[playback.ClipIndex].Name.c_str());
        }
        for (const auto& parameter : machine.Parameters)
        {
            const auto current = runtime.GetAnimatorFloat(id, parameter.Name);
            if (!current) continue;
            float value = *current;
            ImGui::PushID(parameter.Name.c_str());
            ImGui::TextUnformatted(parameter.Name.c_str());
            const auto* spawn = scene->PlayerSpawn();
            if (spawn && spawn->ID == id && parameter.Name == PlayerMoveSpeedParameter)
                ImGui::Text("%.2f m/s (physics)", value);
            else if (ImGui::DragFloat("##RuntimeParameter", &value, 0.05F))
                runtime.SetAnimatorFloat(id, parameter.Name, value);
            ImGui::PopID();
        }
    }

    void AnimatorInspector::DrawGraph(Scene& scene, SceneRuntime& runtime, EntityID id)
    {
        if (!m_GraphOpen) return;
        SelectEntity(id);
        if (std::exchange(m_FocusGraph, false)) ImGui::SetNextWindowFocus();
        ImGui::SetNextWindowSize({720, 470}, ImGuiCond_FirstUseEver);
        if (!ImGui::Begin(EditorDockspace::AnimatorGraph, &m_GraphOpen, ImGuiWindowFlags_NoScrollWithMouse))
        {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_DragNode = m_LinkFrom = 0;
            ImGui::End();
            return;
        }

        const auto* running = runtime.ActiveScene();
        const auto* config = (running ? running : &scene)->FindAnimator(id);
        const auto* model = scene.FindModel(id);
        if (!running && config && !m_Draft) m_Draft = *config;
        auto* edit = !running && m_Draft && m_Draft->StateMachine ? &*m_Draft->StateMachine : nullptr;
        const auto* graph = edit ? edit :
            running && config && config->StateMachine ? &*config->StateMachine : nullptr;
        if (!graph || !model)
        {
            ImGui::TextUnformatted("Select an entity with an animation state machine.");
            ImGui::End();
            return;
        }
        m_GraphDrawn = true;
        const auto* spawn = scene.PlayerSpawn();
        const bool ground = spawn && spawn->ID == id;
        if (edit)
        {
            if (ImGui::Button("Apply")) Apply(scene, *model->Asset, ground);
            ImGui::SameLine();
            ImGui::TextWrapped("Drag a node. Drag its right pin to another node to create a transition.");
            if (!m_Error.empty()) ImGui::TextWrapped("%s", m_Error.c_str());
        }
        else
        {
            ImGui::TextUnformatted(runtime.AnimatorSuspended(id)
                ? "Ground graph suspended; airborne / landing animation has control." : "Live state machine");
            if (const auto speed = runtime.GetAnimatorFloat(id, PlayerMoveSpeedParameter); ground && speed)
                ImGui::Text("MoveSpeed: %.2f m/s (physics)", *speed);
        }
        if (ImGui::Button("Reset View")) { m_Pan = {0, 0}; m_Zoom = 1.0F; }
        ImGui::SameLine();
        ImGui::TextUnformatted("Middle drag: pan | Wheel: zoom");

        const auto screen = ImGui::GetCursorScreenPos();
        const glm::vec2 origin(screen.x, screen.y);
        const auto available = ImGui::GetContentRegionAvail();
        const ImVec2 size(std::max(20.0F, available.x), std::max(230.0F, available.y - 160.0F));
        ImGui::InvisibleButton("##GraphCanvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
        const bool hovered = ImGui::IsItemHovered();
        const auto& io = ImGui::GetIO();
        const glm::vec2 mouse(io.MousePos.x, io.MousePos.y), movement(io.MouseDelta.x, io.MouseDelta.y);
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) m_Pan += movement;
        if (hovered && io.MouseWheel != 0.0F)
        {
            const float zoom = std::clamp(m_Zoom + io.MouseWheel * 0.1F, 0.5F, 1.8F);
            m_Pan -= (mouse - origin - m_Pan) * (zoom / m_Zoom - 1.0F);
            m_Zoom = zoom;
        }
        auto& positions = m_NodePositions[id];
        for (std::size_t i = 0; i < graph->States.size(); ++i)
        {
            // 三个常用地面节点排成三角形，避免 Idle→Run 连线被中间节点盖住。
            constexpr glm::vec2 three[] = {{26, 28}, {150, 132}, {280, 28}};
            const auto position = graph->States.size() == 3 ? three[i] :
                glm::vec2(26.0F + 185.0F * static_cast<float>(i % 3), 28.0F + 110.0F * static_cast<float>(i / 3));
            positions.try_emplace(graph->States[i].ID, position);
        }
        if (m_DragNode && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && edit && positions.contains(m_DragNode))
            positions.at(m_DragNode) += movement / m_Zoom;
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_DragNode = 0;

        const glm::vec2 nodeSize = glm::vec2(136, 56) * m_Zoom;
        const auto topLeft = [&](AnimationStateID state) { return origin + m_Pan + positions.at(state) * m_Zoom; };
        const auto asIm = [](glm::vec2 v) { return ImVec2(v.x, v.y); };
        auto& style = ImGui::GetStyle();
        auto* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect(screen, {screen.x + size.x, screen.y + size.y}, true);
        draw->AddRectFilled(screen, {screen.x + size.x, screen.y + size.y},
            ImGui::GetColorU32(ImGuiCol_FrameBg, 0.7F));
        AnimationStateID hoveredNode = 0, hoveredPin = 0;
        for (auto it = graph->States.rbegin(); hovered && it != graph->States.rend(); ++it)
        {
            const auto p = topLeft(it->ID);
            if (edit && glm::length(mouse - (p + glm::vec2(nodeSize.x, nodeSize.y * 0.5F))) <= 9.0F)
            {
                hoveredPin = it->ID;
                hoveredNode = it->ID;
                break;
            }
            if (mouse.x >= p.x && mouse.y >= p.y && mouse.x <= p.x + nodeSize.x && mouse.y <= p.y + nodeSize.y)
            {
                hoveredNode = it->ID;
                break;
            }
        }

        // 同一对节点上的双向边和并行边分开绘制，方便分别点击。
        const auto arrow = [&](glm::vec2 a, glm::vec2 b, ImU32 color, float width) {
            const auto segment = b - a;
            if (glm::length(segment) < 0.001F) return;
            const auto dir = glm::normalize(segment);
            const glm::vec2 normal(-dir.y, dir.x);
            const auto middle = a + segment * 0.58F;
            draw->AddLine(asIm(a), asIm(b), color, width);
            draw->AddTriangleFilled(asIm(middle + dir * 4.0F),
                asIm(middle - dir * 5.0F + normal * 4.0F), asIm(middle - dir * 5.0F - normal * 4.0F), color);
        };
        const auto exists = [&](AnimationStateID state) {
            return std::any_of(graph->States.begin(), graph->States.end(),
                [state](const auto& entry) { return entry.ID == state; });
        };
        std::optional<std::size_t> hoveredRule;
        float bestDistance = 9.0F;
        for (std::size_t i = 0; i < graph->Transitions.size(); ++i)
        {
            const auto& rule = graph->Transitions[i];
            if (rule.From == rule.To || !exists(rule.From) || !exists(rule.To)) continue;
            const auto a = topLeft(rule.From) + nodeSize * 0.5F;
            const auto b = topLeft(rule.To) + nodeSize * 0.5F;
            if (glm::length(b - a) < 1.0F) continue;
            const auto dir = glm::normalize(b - a);
            const glm::vec2 normal(-dir.y, dir.x);
            const float trim = std::min(nodeSize.x * 0.5F / std::max(0.0001F, std::abs(dir.x)),
                nodeSize.y * 0.5F / std::max(0.0001F, std::abs(dir.y)));
            if (2.0F * trim >= glm::length(b - a)) continue;
            int position = 0, count = 0;
            for (std::size_t j = 0; j < graph->Transitions.size(); ++j)
            {
                const auto& other = graph->Transitions[j];
                if ((other.From == rule.From && other.To == rule.To) ||
                    (other.To == rule.From && other.From == rule.To))
                {
                    ++count;
                    if (j < i) ++position;
                }
            }
            const float lane = (static_cast<float>(position) - (count - 1) * 0.5F) *
                std::min(12.0F, nodeSize.y / std::max(2, count)) * (rule.From < rule.To ? 1.0F : -1.0F);
            const auto start = a + dir * trim + normal * lane;
            const auto end = b - dir * trim + normal * lane;
            const auto segment = end - start;
            const float t = std::clamp(glm::dot(mouse - start, segment) / glm::dot(segment, segment), 0.0F, 1.0F);
            const float distance = glm::length(mouse - (start + segment * t));
            if (hovered && !hoveredNode && distance < bestDistance)
            {
                bestDistance = distance;
                hoveredRule = i;
            }
            const bool selected = m_SelectedRule == i;
            arrow(start, end, ImGui::GetColorU32(selected ? ImGuiCol_HeaderActive : ImGuiCol_TextDisabled),
                selected ? 3.0F : 1.5F);
        }
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        {
            m_SelectedNode = hoveredNode;
            m_SelectedRule = hoveredRule;
            m_LinkFrom = hoveredPin;
            if (edit && hoveredNode && !hoveredPin) m_DragNode = hoveredNode;
        }
        if (m_LinkFrom && exists(m_LinkFrom))
        {
            const auto start = topLeft(m_LinkFrom) + glm::vec2(nodeSize.x, nodeSize.y * 0.5F);
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
                arrow(start, mouse, ImGui::GetColorU32(ImGuiCol_CheckMark), 2.0F);
            else
            {
                if (edit && hoveredNode && m_LinkFrom != hoveredNode && edit->Transitions.size() < edit->MaxTransitions)
                {
                    const auto source = std::find_if(edit->States.begin(), edit->States.end(),
                        [&](const auto& state) { return state.ID == m_LinkFrom; });
                    AnimationStateTransition rule{.From = m_LinkFrom, .To = hoveredNode};
                    if (source->Loop && !edit->Parameters.empty())
                    {
                        rule.Condition = AnimationCondition::GreaterEqual;
                        rule.Parameter = edit->Parameters.front().Name;
                    }
                    edit->Transitions.push_back(std::move(rule));
                    m_SelectedNode = 0;
                    m_SelectedRule = edit->Transitions.size() - 1;
                }
                m_LinkFrom = 0;
            }
        }
        else m_LinkFrom = 0;

        const auto active = running && !runtime.AnimatorSuspended(id) ? runtime.CurrentAnimatorState(id) : 0;
        for (const auto& state : graph->States)
        {
            const auto p = topLeft(state.ID);
            const bool selected = state.ID == m_SelectedNode;
            const bool playing = state.ID == active;
            draw->AddRectFilled(asIm(p), asIm(p + nodeSize),
                ImGui::GetColorU32(playing ? ImGuiCol_HeaderActive : ImGuiCol_FrameBg), style.FrameRounding);
            draw->AddRect(asIm(p), asIm(p + nodeSize),
                ImGui::GetColorU32(playing || selected ? ImGuiCol_CheckMark : ImGuiCol_Border),
                style.FrameRounding, 0, selected ? 2.0F : 1.0F);
            draw->PushClipRect(asIm(p), asIm(p + nodeSize), true);
            draw->AddText(asIm(p + glm::vec2(6, 3)), ImGui::GetColorU32(ImGuiCol_Text), state.Name.c_str());
            if (m_Zoom >= 0.75F)
                draw->AddText(asIm(p + glm::vec2(6, 22)), ImGui::GetColorU32(ImGuiCol_TextDisabled),
                    state.ID == graph->InitialState ? "Entry" : state.ClipName.c_str());
            draw->PopClipRect();
            if (edit)
                draw->AddCircleFilled(asIm(p + glm::vec2(nodeSize.x, nodeSize.y * 0.5F)), 5.0F,
                    ImGui::GetColorU32(ImGuiCol_CheckMark));
        }
        draw->PopClipRect();
        if (hoveredRule && !m_LinkFrom && !m_DragNode)
            ImGui::SetTooltip("Transition #%zu (list priority)", *hoveredRule + 1);
        ImGui::Separator();
        if (m_SelectedRule && *m_SelectedRule < graph->Transitions.size())
        {
            const auto& rule = graph->Transitions[*m_SelectedRule];
            ImGui::Text("Transition #%zu: %s -> %s", *m_SelectedRule + 1,
                StateLabel(*graph, rule.From).c_str(), StateLabel(*graph, rule.To).c_str());
            if (edit)
            {
                const auto index = *m_SelectedRule;
                EditRule(edit->Transitions[index], *edit);
                if (index > 0 && ImGui::Button("Move Up"))
                {
                    std::swap(edit->Transitions[index - 1], edit->Transitions[index]);
                    m_SelectedRule = index - 1;
                }
                else if (index + 1 < edit->Transitions.size() && ImGui::Button("Move Down"))
                {
                    std::swap(edit->Transitions[index + 1], edit->Transitions[index]);
                    m_SelectedRule = index + 1;
                }
                if (ImGui::Button("Delete Transition"))
                {
                    edit->Transitions.erase(edit->Transitions.begin() + *m_SelectedRule);
                    m_SelectedRule.reset();
                }
            }
            else
            {
                ImGui::Text("Blend: %.2f s", rule.BlendSeconds);
                if (rule.Condition == AnimationCondition::OnFinished) ImGui::TextUnformatted("On Finished");
                else ImGui::Text("%s %s %.3f", rule.Parameter.c_str(),
                    rule.Condition == AnimationCondition::GreaterEqual ? ">=" : "<", rule.Threshold);
            }
        }
        else if (m_SelectedNode)
        {
            for (std::size_t i = 0; i < graph->States.size(); ++i)
            {
                const auto& state = graph->States[i];
                if (state.ID != m_SelectedNode) continue;
                ImGui::Text("State: %s", state.Name.c_str());
                if (edit)
                {
                    EditState(edit->States[i], *model->Asset, ground);
                    if (ImGui::Button("Set as Initial State")) edit->InitialState = state.ID;
                }
                else ImGui::Text("Clip: %s | %.2fx | %s", state.ClipName.c_str(), state.PlaybackSpeed,
                    state.Loop ? "Loop" : "Once");
                break;
            }
        }
        ImGui::End();
    }
}
