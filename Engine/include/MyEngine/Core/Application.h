// 文件职责：声明应用程序基类、客户端创建应用的工厂入口以及当前应用的访问接口。
// 集中管理窗口、Layer 栈和 ImGui Overlay，对客户端暴露运行、关闭与事件接入能力。

#pragma once

#include <MyEngine/Core/Events/ApplicationEvent.h>
#include <MyEngine/Core/LayerStack.h>
#include <MyEngine/Core/Window.h>

#include <memory>
#include <string>

namespace MyEngine {

class ImGuiLayer;

// 创建应用时的配置；以后可继续加入资源目录、启动场景等选项。
struct ApplicationSpecification
{
    std::string Name = "MyEngine Application";
    std::uint32_t WindowWidth = 1280, WindowHeight = 720;
    bool VSync = true;
};

// 引擎负责主循环，游戏通过派生应用和 Layer 提供具体功能。
class Application
{
public:
    explicit Application(ApplicationSpecification specification = {});
    virtual ~Application();

    // 应用管理唯一的窗口和 Layer，不能通过复制创建第二套所有权。
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    // Run 由引擎实现；Close 只设置退出标志，循环随后正常结束。
    void Run();
    void Close();
    void OnEvent(Event& event);

    // 按值接收 unique_ptr 表示接管所有权；返回的引用只是借用，不负责销毁。
    Layer& PushLayer(std::unique_ptr<Layer> layer);
    Layer& PushOverlay(std::unique_ptr<Layer> overlay);

    [[nodiscard]] const ApplicationSpecification& Specification() const
    {
        return m_Specification;
    }

    // 返回现有对象的借用引用；调用者不能 delete 应用或窗口。
    static Application& Get();
    Window& GetWindow() { return *m_Window; }
    ImGuiLayer& GetImGuiLayer() { return *m_ImGuiLayer; }

protected:
    // 游戏可选择重写这两个钩子；每次 Run 的循环前后分别调用。
    virtual void OnInit() {}
    virtual void OnShutdown() {}

private:
    bool OnWindowClose(WindowCloseEvent& event);

    ApplicationSpecification m_Specification;
    // 应用独占窗口；成员按声明的反向顺序析构，窗口应比 Layer 活得更久。
    std::unique_ptr<Window> m_Window;
    LayerStack m_LayerStack;
    // 借用 LayerStack 拥有的 UI 层，不另外 delete 或创建第二个 unique_ptr。
    ImGuiLayer* m_ImGuiLayer = nullptr;
    bool m_Running = true;

    // 非拥有指针：供 Get 查询，真正的应用所有者是 main 中的 unique_ptr。
    static Application* s_Instance;
};

// 由 Sandbox 实现：创建派生应用，把所有权交给调用方 main。
std::unique_ptr<Application> CreateApplication(int argc, char** argv);

} // namespace MyEngine
