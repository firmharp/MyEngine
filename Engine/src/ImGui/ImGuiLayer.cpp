// 文件职责：实现 ImGui 上下文及 GLFW、OpenGL 后端的初始化、每帧处理与销毁。
// 根据 ImGui 输入捕获状态阻断游戏层事件，使界面操作与场景控制协调工作。

#include <MyEngine/ImGui/ImGuiLayer.h>
#include <MyEngine/Core/Application.h>
#include <imgui.h>
#include <backends/imgui_impl_glfw.h>
#include <backends/imgui_impl_opengl3.h>
#include <GLFW/glfw3.h>
#include <stdexcept>

namespace MyEngine {

ImGuiLayer::~ImGuiLayer()
{
    // 构造/挂载失败时仍可清理已创建的后端，正常 OnDetach 后再次调用也安全。
    OnDetach();
}

void ImGuiLayer::OnAttach()
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    m_ContextCreated = true;
    try
    {
        auto& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        // 禁用 ini 文件输出，运行目录变化不会影响教学演示布局。
        io.IniFilename = nullptr;
        ImGui::StyleColorsDark();
        auto* window = static_cast<GLFWwindow*>(Application::Get().GetWindow().NativeHandle());
        // true 安装后端回调并保留/串联窗口已有回调，UI 和引擎都收到输入。
        if (!ImGui_ImplGlfw_InitForOpenGL(window, true))
            throw std::runtime_error("ImGui GLFW backend initialization failed");
        m_GLFWInitialized = true;
        if (!ImGui_ImplOpenGL3_Init("#version 330 core"))
            throw std::runtime_error("ImGui OpenGL backend initialization failed");
        m_OpenGLInitialized = true;
    }
    catch (...)
    {
        OnDetach();
        throw;
    }
}

void ImGuiLayer::OnDetach()
{
    // 必须在窗口/上下文销毁前释放 GPU 资源，并恢复原有 GLFW 回调。
    if (m_OpenGLInitialized) ImGui_ImplOpenGL3_Shutdown();
    if (m_GLFWInitialized) ImGui_ImplGlfw_Shutdown();
    if (m_ContextCreated) ImGui::DestroyContext();
    m_OpenGLInitialized = m_GLFWInitialized = m_ContextCreated = false;
}

void ImGuiLayer::Begin()
{
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
}

void ImGuiLayer::End()
{
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void ImGuiLayer::OnEvent(Event& event)
{
    if (!m_BlockEvents || !m_ContextCreated) return;
    const auto& io = ImGui::GetIO();
    // GLFW 消息在 NewFrame 前到达，使用 ImGui 最新已计算的捕获状态。
    // 即使被 UI 捕获，也不能跳过后端输入更新；这里只阻止后续游戏 Layer。
    // 场景相机控制期间已暂停 ImGui 鼠标交互，允许鼠标事件继续传给 GameLayer。
    const bool mouseCaptured =
        event.IsInCategory(EventCategoryMouse) &&
        (io.ConfigFlags & ImGuiConfigFlags_NoMouse) == 0 &&
        io.WantCaptureMouse;
    const bool keyboardCaptured = event.IsInCategory(EventCategoryKeyboard) && io.WantCaptureKeyboard;
    event.Handled |= mouseCaptured || keyboardCaptured;
}

} // namespace MyEngine
