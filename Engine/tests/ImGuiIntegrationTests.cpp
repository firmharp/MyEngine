// 文件职责：使用真实窗口和 OpenGL 上下文验证 ImGui 与引擎的集成。
// 检查 UI 像素、输入捕获、Overlay 事件处理、窗口关闭及鼠标视角输入模式等行为。

#include <MyEngine/Core/Application.h>
#include <MyEngine/Core/Events/ApplicationEvent.h>
#include <MyEngine/Core/Events/KeyEvent.h>
#include <MyEngine/Core/Events/MouseEvent.h>
#include <MyEngine/ImGui/ImGuiLayer.h>
#include <MyEngine/Core/Log.h>
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <cstring>
#include <stdexcept>

namespace {

// 使用真实上下文和官方后端，检查输入确实驱动控件，且不会穿透到游戏。
void Check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

struct ProbeLayer final : MyEngine::Layer
{
    int Keyboard = 0, Mouse = 0, Resize = 0;
    int FocusChanges = 0;
    bool Focused = false;
    void OnEvent(MyEngine::Event& event) override
    {
        if (event.IsInCategory(MyEngine::EventCategoryKeyboard)) ++Keyboard;
        if (event.IsInCategory(MyEngine::EventCategoryMouse)) ++Mouse;
        if (event.GetEventType() == MyEngine::EventType::WindowResize) ++Resize;
        MyEngine::EventDispatcher dispatcher(event);
        dispatcher.Dispatch<MyEngine::WindowFocusEvent>([this](const MyEngine::WindowFocusEvent& focus) {
            ++FocusChanges;
            Focused = focus.Focused();
            return false;
        });
    }
};

// 重用真实 GLFW 注册的回调链：前任窗口回调负责引擎事件，后端负责 UI 输入。
void MouseButton(GLFWwindow* window, int action)
{
    auto callback = glfwSetMouseButtonCallback(window, nullptr);
    glfwSetMouseButtonCallback(window, callback);
    Check(callback != nullptr, "Mouse callback missing");
    callback(window, GLFW_MOUSE_BUTTON_LEFT, action, 0);
}

void Key(GLFWwindow* window, int action)
{
    auto callback = glfwSetKeyCallback(window, nullptr);
    glfwSetKeyCallback(window, callback);
    Check(callback != nullptr, "Key callback missing");
    callback(window, GLFW_KEY_A, 0, action, 0);
}

} // namespace

int main()
{
    try
    {
        MyEngine::Application app({.Name = "ImGui Integration Test", .WindowWidth = 800,
            .WindowHeight = 600, .VSync = false});
        auto probeOwner = std::make_unique<ProbeLayer>();
        auto& probe = *probeOwner;
        app.PushLayer(std::move(probeOwner));
        auto overlayOwner = std::make_unique<ProbeLayer>();
        auto& overlay = *overlayOwner;
        app.PushOverlay(std::move(overlayOwner));
        auto& window = app.GetWindow();
        auto* native = static_cast<GLFWwindow*>(window.NativeHandle());
        glfwFocusWindow(native);
        window.WaitEvents(0.1);

        // 强制两种输入模式，普通桌面也能验证远程拖拽不会进入 GLFW 的回中模式。
        window.SetCursorCaptured(true, MyEngine::MouseLookInput::RelativeCapture);
        Check(glfwGetInputMode(native, GLFW_CURSOR) == GLFW_CURSOR_DISABLED, "Relative capture did not disable cursor");
        window.SetCursorCaptured(true, MyEngine::MouseLookInput::RemoteDrag);
        Check(glfwGetInputMode(native, GLFW_CURSOR) == GLFW_CURSOR_NORMAL, "Remote drag must keep normal cursor");
        window.SetCursorCaptured(false);
        Check(glfwGetInputMode(native, GLFW_CURSOR) == GLFW_CURSOR_NORMAL, "Mouse look did not release cursor");

        const auto focusCallback = glfwSetWindowFocusCallback(native, nullptr);
        glfwSetWindowFocusCallback(native, focusCallback);
        Check(focusCallback != nullptr, "Focus callback missing");
        const int initialFocusChanges = probe.FocusChanges;
        focusCallback(native, GLFW_FALSE);
        Check(probe.FocusChanges == initialFocusChanges + 1 && !probe.Focused,
            "Focus loss was not forwarded through the ImGui callback");
        focusCallback(native, GLFW_TRUE);
        Check(probe.FocusChanges == initialFocusChanges + 2 && probe.Focused,
            "Focus gain was not forwarded through the ImGui callback");
        // 自动测试使用合成输入，不依赖真实鼠标所在位置；单 viewport 按坐标推断悬停。
        // 仅测试关闭 OS 悬停查询标志，生产代码仍使用官方后端的完整行为。
        ImGui::GetIO().BackendFlags &= ~ImGuiBackendFlags_HasMouseHoveredViewport;
        ImVec2 syntheticMouse(600, 400);
        char text[64] = {};
        ImVec2 textPosition, colorPosition, exitPosition;
        int vertices = 0;

        auto frame = [&] {
            window.PollEvents();
            // 调用窗口真实注册的 C 回调链，防止无人操作的桌面轮询覆盖合成坐标。
            auto enter = glfwSetCursorEnterCallback(native, nullptr);
            glfwSetCursorEnterCallback(native, enter);
            auto position = glfwSetCursorPosCallback(native, nullptr);
            glfwSetCursorPosCallback(native, position);
            Check(enter && position, "Cursor callbacks missing");
            enter(native, GLFW_TRUE);
            position(native, syntheticMouse.x, syntheticMouse.y);
            window.BeginFrame();
            app.GetImGuiLayer().Begin();
            ImGui::SetNextWindowPos(ImVec2(20, 20));
            ImGui::SetNextWindowSize(ImVec2(360, 250));
            ImGui::Begin("Integration panel", nullptr, ImGuiWindowFlags_NoResize);
            ImGui::InputText("Text", text, sizeof(text));
            textPosition = ImGui::GetItemRectMin();
            if (ImGui::Button("Change background")) window.SetClearColor({0.7F, 0.2F, 0.1F, 1.0F});
            colorPosition = ImGui::GetItemRectMin();
            if (ImGui::Button("Exit")) window.RequestClose();
            exitPosition = ImGui::GetItemRectMin();
            ImGui::End();
            app.GetImGuiLayer().End();
            vertices = ImGui::GetDrawData()->TotalVtxCount;
        };
        auto move = [&](ImVec2 position) {
            syntheticMouse = ImVec2(position.x + 6, position.y + 6);
            frame(); frame();
        };
        auto click = [&](ImVec2 position) {
            move(position);
            // ImGui 1.87 的输入队列分帧展开事件，每个状态留出足够帧来处理。
            MouseButton(native, GLFW_PRESS); frame(); frame(); frame();
            MouseButton(native, GLFW_RELEASE); frame(); frame(); frame();
        };

        frame(); frame();
        Check(vertices > 0, "ImGui produced no geometry");
        // 从后缓冲读取像素，验证 GPU 实际画了 UI，且没有在 UI 后再次清屏。
        unsigned char background[4], panel[4];
        glReadPixels(700, 50, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, background);
        glReadPixels(40, 560, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, panel);
        Check(std::memcmp(background, panel, 3) != 0, "UI pixels equal background");
        Check(glGetError() == GL_NO_ERROR, "OpenGL error while rendering UI");
        window.Present();

        move(textPosition);
        Check(ImGui::GetIO().WantCaptureMouse, "UI did not request mouse capture");
        const int mouseBefore = probe.Mouse, overlayMouseBefore = overlay.Mouse;
        click(textPosition);
        Check(probe.Mouse == mouseBefore && overlay.Mouse == overlayMouseBefore,
            "UI mouse click leaked to game or client overlay");
        Check(ImGui::GetIO().WantCaptureKeyboard, "Text field did not capture keyboard");
        const int keyboardBefore = probe.Keyboard, overlayKeyboardBefore = overlay.Keyboard;
        Key(native, GLFW_PRESS);
        auto characterCallback = glfwSetCharCallback(native, nullptr);
        glfwSetCharCallback(native, characterCallback);
        Check(characterCallback != nullptr, "Text callback missing");
        characterCallback(native, 'a');
        frame();
        Key(native, GLFW_RELEASE); frame();
        Check(std::strcmp(text, "a") == 0, "Text input did not reach ImGui");
        Check(probe.Keyboard == keyboardBefore && overlay.Keyboard == overlayKeyboardBefore,
            "UI keyboard input leaked to game");

        // 关闭拦截后同一条回调链应继续把输入交给游戏层。
        app.GetImGuiLayer().SetBlockEvents(false);
        Key(native, GLFW_PRESS); Key(native, GLFW_RELEASE);
        MouseButton(native, GLFW_PRESS); MouseButton(native, GLFW_RELEASE);
        Check(probe.Keyboard == keyboardBefore + 2 && probe.Mouse == mouseBefore + 2,
            "Disabling capture did not restore game input");
        app.GetImGuiLayer().SetBlockEvents(true);
        frame(); frame(); frame(); frame();

        click(colorPosition);
        frame();
        glReadPixels(700, 50, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, background);
        Check(background[0] > 170 && background[1] > 40 && background[1] < 65,
            "UI background control did not affect clear color");

        // 点击面板外的背景撤销键盘焦点，游戏重新收到未捕获输入。
        click(ImVec2(600, 400)); frame();
        Check(!ImGui::GetIO().WantCaptureMouse && !ImGui::GetIO().WantCaptureKeyboard,
            "Input capture was not released outside UI");
        const int outsideBefore = probe.Keyboard;
        Key(native, GLFW_PRESS); Key(native, GLFW_RELEASE);
        Check(probe.Keyboard == outsideBefore + 2, "Outside keyboard input did not reach game");
        window.SetSize(820, 620);
        window.PollEvents();
        Check(probe.Resize > 0, "Window resize was swallowed by UI");
        frame();
        click(exitPosition);
        Check(glfwWindowShouldClose(native), "UI Exit button did not request close");
        window.PollEvents();
        MyEngine::Log::Info("ImGui integration passed: GPU pixels, text, mouse/keyboard capture, overlays, color, close.");
        return 0;
    }
    catch (const std::exception& exception)
    {
        MyEngine::Log::Error(exception.what());
        return 1;
    }
}
