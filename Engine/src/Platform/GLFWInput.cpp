// 文件职责：通过当前应用窗口的 GLFW 原生句柄实现键盘和鼠标按钮状态轮询。
// 将引擎 Input 接口转为底层查询，供 WASD 移动等连续输入逻辑使用。

#include <MyEngine/Core/Input.h>
#include <MyEngine/Core/Application.h>

#include <GLFW/glfw3.h>

namespace MyEngine {

bool Input::IsKeyPressed(KeyCode key)
{
    // TODO：由你实现。
    auto& window = Application::Get().GetWindow();
    // 1. 获取当前应用的窗口和 NativeHandle。
    void* handle = window.NativeHandle();
    // 2. 将原生句柄转换为 GLFWwindow*。
    auto* glfwWindow = static_cast<GLFWwindow*>(handle);
    // 3. 调用 glfwGetKey 查询 key，并判断是否为 GLFW_PRESS。
    int state = glfwGetKey(glfwWindow, key);
    return state == GLFW_PRESS;
}

bool Input::IsMouseButtonPressed(int button)
{
    auto& window = Application::Get().GetWindow();
    auto* native = static_cast<GLFWwindow*>(window.NativeHandle());

    return glfwGetMouseButton(native, button) == GLFW_PRESS;
}

} // namespace MyEngine
