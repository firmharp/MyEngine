// 文件职责：定义可挂载逻辑模块 Layer 及其生命周期、每帧更新、ImGui 绘制与事件钩子。
// GameLayer 和 ImGuiLayer 等派生类通过重写钩子接入应用主循环。

#pragma once

#include <MyEngine/Core/Events/Event.h>
#include <MyEngine/Core/Timestep.h>

#include <string>
#include <utility>

namespace MyEngine {

// 一个可挂载的逻辑模块，例如游戏场景、调试界面或编辑器面板。
class Layer
{
public:
    // explicit 禁止由字符串隐式转换成 Layer；move 将名称资源转入成员。
    explicit Layer(std::string name = "Layer")
        : m_Name(std::move(name))
    {
    }

    // unique_ptr<Layer> 可持有 GameLayer：虚析构确保派生类正确销毁。
    virtual ~Layer() = default;

    // 加入 LayerStack 后调用，用于加载资源和初始化。
    virtual void OnAttach() {}
    // 卸载前调用，用于取消订阅、保存状态；应避免抛出异常。
    virtual void OnDetach() {}
    // 每帧调用；派生类按 dt 更新游戏逻辑。空实现让不需要更新的 Layer 可不重写。
    // (void) 参数表示有意不使用参数，抑制编译器警告。
    virtual void OnUpdate(Timestep timestep) { (void)timestep; }
    // 在 ImGui::NewFrame 与 Render 之间调用，只提交 UI 控件，不负责交换画面。
    virtual void OnImGuiRender() {}
    // 同步接收事件；Event& 是借用引用，不应保存到后续帧使用。
    virtual void OnEvent(Event& event) { (void)event; }

    [[nodiscard]] const std::string& Name() const { return m_Name; }

private:
    std::string m_Name;
};

} // namespace MyEngine
