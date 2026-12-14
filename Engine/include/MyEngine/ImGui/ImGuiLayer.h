// 文件职责：声明管理 Dear ImGui 生命周期的 Overlay，以及每帧 UI 的开始、结束和事件阻断接口。
// 作为引擎与 ImGui 的连接层，让游戏和编辑器 Layer 可以提交 UI 并正确处理输入捕获。

#pragma once

#include <MyEngine/Core/Layer.h>

namespace MyEngine {

// 管理 ImGui 上下文与两个后端，作为 Overlay 由应用拥有。
class ImGuiLayer final : public Layer
{
public:
    ImGuiLayer() : Layer("ImGuiLayer") {}
    ~ImGuiLayer() override;
    void OnAttach() override;
    void OnDetach() override;
    void OnEvent(Event& event) override;
    void Begin();
    void End();
    // 调试开关仅控制是否阻止游戏收到事件，不阻止 ImGui 自己接收输入。
    void SetBlockEvents(bool block) { m_BlockEvents = block; }
    [[nodiscard]] bool BlockEvents() const { return m_BlockEvents; }
private:
    bool m_ContextCreated = false;
    bool m_GLFWInitialized = false;
    bool m_OpenGLInitialized = false;
    bool m_BlockEvents = true;
};

} // namespace MyEngine
