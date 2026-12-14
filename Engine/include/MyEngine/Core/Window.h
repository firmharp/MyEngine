// 文件职责：声明窗口抽象接口、窗口配置、事件回调与鼠标视角输入模式。
// 对上层提供窗口状态、帧处理和原生句柄访问，具体 GLFW 与 OpenGL 实现位于平台层。

#pragma once

#include <MyEngine/Core/Events/Event.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <array>

namespace MyEngine {

// 窗口创建参数；Width/Height 是逻辑窗口尺寸，可能不同于 framebuffer 像素尺寸。
struct WindowSpecification
{
    std::string Title = "MyEngine";
    std::uint32_t Width = 1280, Height = 720;
    bool VSync = true;
};

enum class MouseLookInput
{
    Automatic, // Windows 远程会话使用绝对坐标拖拽，本地使用相对捕获。
    RelativeCapture,
    RemoteDrag
};

// 平台无关窗口接口，所有操作在主线程进行，GLFW 细节隐藏在实现中。
class Window
{
public:
    using EventCallback = std::function<void(Event&)>;
    // 通过 unique_ptr<Window> 销毁 GLFWWindow 时，需要虚析构执行底层清理。
    virtual ~Window() = default;
    // 非阻塞处理消息；最小化时使用 WaitEvents 等待消息，减少 CPU 空转。
    virtual void PollEvents() = 0;
    virtual void WaitEvents(double timeoutSeconds) = 0;
    // 清屏必须在游戏和 UI 绘制前执行；Present 只负责交换缓冲区。
    virtual void BeginFrame() = 0;
    virtual void Present() = 0;
    virtual void SetClearColor(const std::array<float, 4>& color) = 0;
    [[nodiscard]] virtual std::array<float, 4> ClearColor() const = 0;
    // 平台适配层借用原生句柄，不转移所有权；游戏逻辑无需使用它。
    [[nodiscard]] virtual void* NativeHandle() const = 0;
    // 回调同步接收借用 Event&，不要保存事件地址。
    virtual void SetEventCallback(EventCallback callback) = 0;
    virtual void SetVSync(bool enabled) = 0;
    virtual void SetTitle(const std::string& title) = 0;
    virtual void SetSize(std::uint32_t width, std::uint32_t height) = 0;
    // 设置关闭请求，下一次处理消息时转换成 WindowCloseEvent。
    virtual void RequestClose() = 0;
    // 进入视角控制。远程拖拽保留可见光标，且不主动移动系统光标。
    virtual void SetCursorCaptured(bool captured, MouseLookInput input = MouseLookInput::Automatic) = 0;
    [[nodiscard]] virtual std::uint32_t Width() const = 0;
    [[nodiscard]] virtual std::uint32_t Height() const = 0;
    [[nodiscard]] virtual bool IsMinimized() const = 0;
    [[nodiscard]] virtual bool IsFocused() const = 0;
    // 工厂返回唯一所有权；调用方无需知道实际平台窗口类型。
    static std::unique_ptr<Window> Create(const WindowSpecification& specification = {});
};

} // namespace MyEngine
