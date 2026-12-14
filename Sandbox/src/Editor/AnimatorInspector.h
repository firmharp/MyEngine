// 文件职责：维护独立的动画组件编辑草稿，并把通过校验的配置提交给场景。
#pragma once

#include <MyEngine/Scene/Scene.h>
#include <string>
#include <unordered_map>

namespace MyEngine { class SceneRuntime; }

namespace Sandbox {
    class AnimatorInspector final
    {
    public:
        void Draw(MyEngine::Scene& scene, MyEngine::EntityID id, const MyEngine::Model& model, bool isPlayerSpawn);
        void DrawRuntime(MyEngine::SceneRuntime& runtime, MyEngine::EntityID id);
        void DrawGraph(MyEngine::Scene& scene, MyEngine::SceneRuntime& runtime, MyEngine::EntityID id);
        void OpenGraph() { m_GraphOpen = m_FocusGraph = true; }
        [[nodiscard]] bool GraphDrawn() const { return m_GraphDrawn; }
        void Reset();

    private:
        void SelectEntity(MyEngine::EntityID id);
        void Apply(MyEngine::Scene& scene, const MyEngine::Model& model, bool isPlayerSpawn);

        MyEngine::EntityID m_Entity = 0;
        std::optional<MyEngine::AnimatorComponent> m_Draft;
        std::string m_Error;
        bool m_GraphOpen = false;
        bool m_FocusGraph = false;
        bool m_GraphDrawn = false;
        MyEngine::AnimationStateID m_SelectedNode = 0;
        MyEngine::AnimationStateID m_DragNode = 0;
        MyEngine::AnimationStateID m_LinkFrom = 0;
        std::optional<std::size_t> m_SelectedRule;
        glm::vec2 m_Pan{0.0F};
        float m_Zoom = 1.0F;
        std::unordered_map<MyEngine::EntityID, std::unordered_map<MyEngine::AnimationStateID, glm::vec2>> m_NodePositions;
    };
}
