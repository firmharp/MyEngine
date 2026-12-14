// 文件职责：实现 GLFW 窗口与 OpenGL 上下文，加载 GLAD，并将窗口和输入回调转换为引擎事件。
// 处理帧交换、尺寸与焦点状态、光标捕获，以及适配本机和远程桌面的鼠标视角输入。

#include <MyEngine/Core/Window.h>
#include <MyEngine/Core/Log.h>
#include <MyEngine/Core/Events/ApplicationEvent.h>
#include <MyEngine/Core/Events/KeyEvent.h>
#include <MyEngine/Core/Events/MouseEvent.h>

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <exception>
#include <stdexcept>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#include <wtsapi32.h>
#endif

namespace MyEngine {
namespace {

bool IsRemoteDesktopSession()
{
#ifdef _WIN32
    if (GetSystemMetrics(SM_REMOTESESSION) || GetSystemMetrics(SM_REMOTECONTROL))
        return true;

    // 某些 Windows 远程会话仍会报告 SM_REMOTESESSION == 0。
    // WTS 协议类型 0 表示控制台，2 表示 RDP。
    LPWSTR data = nullptr;
    DWORD bytes = 0;
    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
        WTSClientProtocolType, &data, &bytes))
    {
        const bool remote = data && bytes >= sizeof(USHORT) &&
            *reinterpret_cast<const USHORT*>(data) != 0;
        WTSFreeMemory(data);
        return remote;
    }
#endif
    return false;
}

// 记录存活窗口数量：第一个窗口初始化 GLFW，最后一个窗口关闭时终止 GLFW。
unsigned int s_WindowCount = 0;

// 具体实现只放在 .cpp 内；游戏端只接触 Window 抽象接口。
class GLFWWindow final : public Window
{
public:
    explicit GLFWWindow(const WindowSpecification& specification)
    {
        if (specification.Width == 0 || specification.Height == 0 ||
            specification.Width > 16384 || specification.Height > 16384)
            throw std::invalid_argument("Window size must be in [1, 16384]");

        // GLFW 是进程级库，多窗口共用一次初始化。
        if (s_WindowCount == 0)
        {
            glfwSetErrorCallback([](int code, const char* description) {
                Log::Error("GLFW ", code, ": ", description);
            });
            if (!glfwInit())
                throw std::runtime_error("Failed to initialize GLFW");
        }

        // 请求 OpenGL 3.3 Core 上下文；GLFW 负责窗口，上下文中的 OpenGL 负责绘图。
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        m_Window = glfwCreateWindow(static_cast<int>(specification.Width),
            static_cast<int>(specification.Height), specification.Title.c_str(), nullptr, nullptr);
        // 创建失败时还没有完整 C++ 对象，不能指望其析构函数做清理。
        if (!m_Window)
        {
            if (s_WindowCount == 0) glfwTerminate();
            throw std::runtime_error("Failed to create an OpenGL 3.3 window");
        }
        ++s_WindowCount;
        m_Width = specification.Width;
        m_Height = specification.Height;
        // OpenGL 命令作用于当前线程绑定的上下文。
        glfwMakeContextCurrent(m_Window);
        // 先创建并绑定上下文，再加载现代 OpenGL 函数地址；顺序不能颠倒。
        const int version = gladLoadGL(glfwGetProcAddress);
        if (version == 0 || !GLAD_GL_VERSION_3_3)
        {
            glfwDestroyWindow(m_Window);
            m_Window = nullptr;
            if (--s_WindowCount == 0) glfwTerminate();
            throw std::runtime_error("GLAD could not load OpenGL 3.3");
        }
        glEnable(GL_DEPTH_TEST);
        SetVSync(specification.VSync);
        Log::Info("OpenGL ", reinterpret_cast<const char*>(glGetString(GL_VERSION)));
        // GLFW 的 C 回调不能捕获 this；通过 user pointer 找回所属 C++ 窗口。
        // 此处是非拥有指针，GLFW 不负责删除 this。
        glfwSetWindowUserPointer(m_Window, this);

        // 把平台回调转换成引擎事件：事件在栈上创建，同步分发后立即销毁。
        glfwSetWindowSizeCallback(m_Window, [](GLFWwindow* window, int width, int height) {
            auto& self = Self(window);
            self.m_Width = static_cast<std::uint32_t>(width);
            self.m_Height = static_cast<std::uint32_t>(height);
            WindowResizeEvent event(self.m_Width, self.m_Height);
            self.Emit(event);
        });
        glfwSetWindowCloseCallback(m_Window, [](GLFWwindow* window) {
            Self(window).EmitClose();
        });
        glfwSetWindowFocusCallback(m_Window, [](GLFWwindow* window, int focused) {
            WindowFocusEvent event(focused == GLFW_TRUE);
            Self(window).Emit(event);
        });
        // 保留首次按下、自动重复、释放三个动作的区别。
        glfwSetKeyCallback(m_Window, [](GLFWwindow* window, int key, int scancode, int action, int mods) {
            if (action == GLFW_RELEASE)
            {
                KeyReleasedEvent event(key, scancode, mods);
                Self(window).Emit(event);
            }
            else if (action == GLFW_PRESS || action == GLFW_REPEAT)
            {
                KeyPressedEvent event(key, action == GLFW_REPEAT, scancode, mods);
                Self(window).Emit(event);
            }
        });
        // 文本回调与按键回调分开，文本值是 Unicode 码点。
        glfwSetCharCallback(m_Window, [](GLFWwindow* window, unsigned int codepoint) {
            KeyTypedEvent event(codepoint);
            Self(window).Emit(event);
        });
        glfwSetCursorPosCallback(m_Window, [](GLFWwindow* window, double x, double y) {
            MouseMovedEvent event(x, y);
            Self(window).Emit(event);
        });
        glfwSetScrollCallback(m_Window, [](GLFWwindow* window, double x, double y) {
            MouseScrolledEvent event(x, y);
            Self(window).Emit(event);
        });
        glfwSetMouseButtonCallback(m_Window, [](GLFWwindow* window, int button, int action, int mods) {
            if (action == GLFW_PRESS)
            {
                MouseButtonPressedEvent event(button, mods);
                Self(window).Emit(event);
            }
            else if (action == GLFW_RELEASE)
            {
                MouseButtonReleasedEvent event(button, mods);
                Self(window).Emit(event);
            }
        });
    }

    // 外部 unique_ptr<Window> 销毁本对象，虚析构再释放 C API 的原生句柄。
    ~GLFWWindow() override
    {
        glfwDestroyWindow(m_Window);
        if (--s_WindowCount == 0) glfwTerminate();
    }

    // GLFW 调用回调后，统一处理关闭请求和回调捕获的异常。
    void PollEvents() override { glfwPollEvents(); FinishEvents(); }
    void WaitEvents(double timeoutSeconds) override { glfwWaitEventsTimeout(timeoutSeconds); FinishEvents(); }
    void BeginFrame() override
    {
        glfwMakeContextCurrent(m_Window);
        int width = 0, height = 0;
        // 使用真实像素尺寸设置 viewport，兼容高 DPI 下逻辑尺寸与像素尺寸不同。
        glfwGetFramebufferSize(m_Window, &width, &height);
        glViewport(0, 0, width, height);
        // 帧开始先清屏；游戏和 ImGui 之后绘制，不会再被 Present 清掉。
        glClearColor(m_ClearColor[0], m_ClearColor[1], m_ClearColor[2], m_ClearColor[3]);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    void Present() override
    {
        // 交换前后缓冲区，把已绘制的背景显示到窗口。
        glfwSwapBuffers(m_Window);
    }
    void SetClearColor(const std::array<float, 4>& color) override { m_ClearColor = color; }
    std::array<float, 4> ClearColor() const override { return m_ClearColor; }
    void* NativeHandle() const override { return m_Window; }
    void SetEventCallback(EventCallback callback) override { m_Callback = std::move(callback); }
    // 开启时交换间隔为 1，让画面交换通常跟随显示器刷新。
    void SetVSync(bool enabled) override
    { glfwMakeContextCurrent(m_Window); glfwSwapInterval(enabled ? 1 : 0); }
    void SetTitle(const std::string& title) override { glfwSetWindowTitle(m_Window, title.c_str()); }
    void SetSize(std::uint32_t width, std::uint32_t height) override
    {
        if (width == 0 || height == 0 || width > 16384 || height > 16384)
            throw std::invalid_argument("Window size must be in [1, 16384]");
        // 该调用也可能同步触发 resize 回调，随后需检查回调中是否发生异常。
        glfwSetWindowSize(m_Window, static_cast<int>(width), static_cast<int>(height));
        FinishEvents();
    }
    void SetCursorCaptured(bool captured, MouseLookInput input) override
    {
        const bool remoteDrag = captured && (input == MouseLookInput::RemoteDrag ||
            (input == MouseLookInput::Automatic && IsRemoteDesktopSession()));
        // GLFW_CURSOR_DISABLED 会回中。绝对坐标来源继续走正常光标模式，
        // 视角控制只读取按住右键期间的位移，避免把回中算进旋转量。
        glfwSetInputMode(m_Window, GLFW_CURSOR,
            captured && !remoteDrag ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
        if (captured)
            Log::Info("Mouse look input: ", remoteDrag ? "Remote drag" : "Relative capture");
    }

    bool IsFocused() const override
    {
        return glfwGetWindowAttrib(m_Window, GLFW_FOCUSED) == GLFW_TRUE;
    }
    // 设置关闭标志不会立即销毁窗口，FinishEvents 会把它转换成关闭事件。
    void RequestClose() override { glfwSetWindowShouldClose(m_Window, GLFW_TRUE); }
    std::uint32_t Width() const override { return m_Width; }
    std::uint32_t Height() const override { return m_Height; }
    bool IsMinimized() const override
    { return glfwGetWindowAttrib(m_Window, GLFW_ICONIFIED) == GLFW_TRUE || m_Width == 0 || m_Height == 0; }

private:
    static GLFWWindow& Self(GLFWwindow* window)
    { return *static_cast<GLFWWindow*>(glfwGetWindowUserPointer(window)); }
    void Emit(Event& event) noexcept
    {
        // 不让 C++ 异常穿过 GLFW 的 C 回调栈；保存后在 GLFW 返回时重新抛出。
        try { if (m_Callback) m_Callback(event); }
        catch (...) { if (!m_CallbackException) m_CallbackException = std::current_exception(); }
    }
    void EmitClose() noexcept
    {
        // 多次处理 should-close 标志也只产生一次关闭事件。
        if (m_CloseEmitted) return;
        m_CloseEmitted = true;
        WindowCloseEvent event;
        Emit(event);
    }
    void FinishEvents()
    {
        if (glfwWindowShouldClose(m_Window)) EmitClose();
        if (m_CallbackException)
        {
            // 取走并清空待处理异常，避免下一次事件处理重复抛出。
            auto exception = std::exchange(m_CallbackException, {});
            std::rethrow_exception(exception);
        }
    }
    // C API 句柄由本类拥有，必须调用 glfwDestroyWindow，不能直接 delete。
    // 外部 unique_ptr 管理的是 GLFWWindow 对象，两层资源清理由析构串联起来。
    GLFWwindow* m_Window = nullptr;
    std::uint32_t m_Width = 0, m_Height = 0;
    EventCallback m_Callback;
    std::exception_ptr m_CallbackException;
    bool m_CloseEmitted = false;
    std::array<float, 4> m_ClearColor = {0.10F, 0.16F, 0.24F, 1.0F};
};

} // namespace

std::unique_ptr<Window> Window::Create(const WindowSpecification& specification)
{
    // 创建派生对象，返回时转为 unique_ptr<Window>，转移所有权但不切割对象。
    return std::make_unique<GLFWWindow>(specification);
}

} // namespace MyEngine
