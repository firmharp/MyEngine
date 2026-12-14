// 文件职责：实现应用初始化、主循环、窗口事件接入和 Layer 更新调度。
// 协调每帧时间、ImGui 绘制及事件反向传播，并在退出时按生命周期释放各层与窗口资源。

#include <MyEngine/Core/Application.h>

#include <MyEngine/Core/Log.h>
#include <MyEngine/ImGui/ImGuiLayer.h>

#include <chrono>
#include <stdexcept>
#include <utility>
#include <algorithm>

namespace MyEngine {

Application* Application::s_Instance = nullptr;

Application::Application(ApplicationSpecification specification)
    : m_Specification(std::move(specification))
{
    if (s_Instance != nullptr)
        throw std::logic_error("Only one Application can exist at a time");

    // 工厂返回临时 unique_ptr，移动赋值给成员后，应用成为窗口的唯一所有者。
    m_Window = Window::Create({m_Specification.Name, m_Specification.WindowWidth,
        m_Specification.WindowHeight, m_Specification.VSync});
    // 捕获 this 只借用应用；窗口消息统一交给应用进行事件分发。
    m_Window->SetEventCallback([this](Event& event) { OnEvent(event); });
    s_Instance = this;
    try
    {
        auto ui = std::make_unique<ImGuiLayer>();
        m_ImGuiLayer = ui.get();
        PushOverlay(std::move(ui));
    }
    catch (...)
    {
        // 构造失败时本对象析构不执行，先清理 Layer 并撤销全局借用指针。
        m_LayerStack.Clear();
        s_Instance = nullptr;
        throw;
    }
}

Application::~Application()
{
    // 先卸载 Layer，保证 OnDetach 仍可通过 Get 使用应用和窗口上下文。
    // 清空容器会销毁其中的 unique_ptr，并自动删除各个 Layer。
    m_LayerStack.Clear();
    m_ImGuiLayer = nullptr;
    s_Instance = nullptr;
}

void Application::Run()
{
    Log::Info("Starting ", m_Specification.Name);
    OnInit();

    // 单调时钟不受系统时间调整影响，适合测量帧间隔。
    auto previousFrame = std::chrono::steady_clock::now();
    while (m_Running)
    {
        // 先处理窗口输入；关闭事件可能在这里将 m_Running 改为 false。
        m_Window->PollEvents();
        if (!m_Running) break;
        if (m_Window->IsMinimized())
        {
            // 最小化暂停更新，并重置计时，避免恢复后将等待时间当作一帧。
            m_Window->WaitEvents(0.1);
            previousFrame = std::chrono::steady_clock::now();
            continue;
        }
        const auto currentFrame = std::chrono::steady_clock::now();
        const auto elapsed = std::chrono::duration<float>(currentFrame - previousFrame);
        previousFrame = currentFrame;

        // 限制拖动窗口或断点造成的过大 dt；这不等同于固定物理时间步长。
        const Timestep timestep(std::min(elapsed.count(), 0.1F));
        m_Window->BeginFrame();
        m_ImGuiLayer->Begin();
        // 引用遍历 unique_ptr，不能按值复制；虚函数调用进入真实的派生 Layer。
        for (auto& layer : m_LayerStack)
            layer->OnUpdate(timestep);
        // 所有 Layer 在同一个 ImGui 帧内提交自己的界面，最后统一绘制。
        for (auto& layer : m_LayerStack)
            layer->OnImGuiRender();
        m_ImGuiLayer->End();
        // 更新完成后交换画面，默认 VSync 由窗口实现控制。
        if (m_Running) m_Window->Present();
    }

    OnShutdown();
    Log::Info("Stopped ", m_Specification.Name);
}

void Application::Close()
{
    m_Running = false;
}

void Application::OnEvent(Event& event)
{
    // 应用优先消费关闭事件，其他事件再交给 Layer。
    EventDispatcher dispatcher(event);
    dispatcher.Dispatch<WindowCloseEvent>([this](WindowCloseEvent& closeEvent) {
        return OnWindowClose(closeEvent);
    });

    // UI 捕获优先于所有客户端 Overlay，避免新 Overlay 插在 UI 上方导致穿透。
    if (!event.Handled && m_ImGuiLayer) m_ImGuiLayer->OnEvent(event);

    // 栈顶 Overlay 先接收事件；某层消费后，底层不再收到该事件。
    for (auto iterator = m_LayerStack.rbegin(); iterator != m_LayerStack.rend(); ++iterator)
    {
        if (event.Handled)
            break;
        if (iterator->get() != m_ImGuiLayer) (*iterator)->OnEvent(event);
    }
}

Layer& Application::PushLayer(std::unique_ptr<Layer> layer)
{
    // 命名的 unique_ptr 是左值，必须显式 move 才能继续转交给 LayerStack。
    // 转交后本地 layer 为空，但 Layer 对象本身没有搬动或复制。
    return m_LayerStack.PushLayer(std::move(layer));
}

Layer& Application::PushOverlay(std::unique_ptr<Layer> overlay)
{
    // Overlay 与普通 Layer 使用相同的独占所有权规则。
    return m_LayerStack.PushOverlay(std::move(overlay));
}

Application& Application::Get()
{
    if (s_Instance == nullptr)
        throw std::logic_error("Application has not been created");
    // 解引用返回借用引用；不会创建应用副本，也不会转移所有权。
    return *s_Instance;
}

bool Application::OnWindowClose(WindowCloseEvent& event)
{
    (void)event;
    Close();
    return true;
}

} // namespace MyEngine
