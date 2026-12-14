# M1：窗口、上下文和事件

## 本阶段目标

把三帧控制台演示变成真实窗口。Sandbox 只使用引擎 API，GLFW 类型和 OpenGL 调用保留在 `Engine/src/Platform/GLFWWindow.cpp` 中。

## 阅读顺序

1. `Engine/include/MyEngine/Core/Window.h`：窗口配置和平台无关接口。
2. `Engine/src/Platform/GLFWWindow.cpp`：GLFW 初始化、上下文、回调和资源销毁。
3. `Engine/src/Core/Application.cpp`：创建窗口和主循环。
4. `Engine/include/MyEngine/Core/Events/KeyEvent.h`、`MouseEvent.h`：输入数据类型。
5. `Sandbox/src/SandboxApp.cpp`：Esc 退出和事件日志。

## 创建窗口

`Application` 构造时调用 `Window::Create()`。工厂返回 `unique_ptr<Window>`，实际对象是 `GLFWWindow`。

GLFW 请求 OpenGL 3.3 core 上下文，创建窗口、使上下文成为当前上下文、开启 VSync，并打印 OpenGL 版本。失败时抛出异常，入口统一输出错误。

本阶段只用系统 OpenGL 导出的基础函数清屏，例如 glClear/glViewport，无需 GLAD。现代 Shader/Buffer 阶段再引入函数加载器。清屏暂放在 Present 内，M3 应移到 Renderer，以避免覆盖游戏绘制。

以上是 M1 时的实现记录。M2 已接入 GLAD，并把清屏移到 BeginFrame，Present 现在只交换缓冲区，具体见 [M2_GLAD_IMGUI.md](M2_GLAD_IMGUI.md)。

## 事件流

```
操作系统消息 → GLFW 回调 → 引擎 Event → Window 的 EventCallback
    → Application::OnEvent → Overlay 到普通 Layer 的反向传播
```

glfwSetWindowUserPointer 把 C 回调中的窗口句柄与 C++ 对象关联起来。

事件在栈上创建并同步分发，不得保存 Event& 或其地址供以后使用；异步消费需要复制数据或另建拥有事件对象的队列。回调里抛出的异常会被捕获，在 GLFW 返回后再抛出。

close 由 Application 优先消费，普通 Layer 不会收到已 Handled 的 close 事件。Esc 由 GameLayer 接收，调用 Window::RequestClose；下一轮事件处理产生同样的 WindowCloseEvent。

物理按键与文字分开：KeyPressedEvent 携带键码、扫描码、修饰键和 repeat；KeyTypedEvent 携带 Unicode 码点。鼠标位置以窗口内容区左上角为原点，x 向右，y 向下，使用窗口坐标而非 framebuffer 像素。逻辑尺寸用于 resize 事件，实际 framebuffer 尺寸用于 glViewport，以处理显示缩放。

## 每帧顺序

```
PollEvents → 已关闭则退出 → 最小化则 WaitEvents 并暂停更新
    → 计算并限制 dt → Layer::OnUpdate → 清屏并交换缓冲区
```

VSync 默认开启。拖动窗口和断点可能产生很大帧间隔，dt 上限为 0.1 秒；这只是防止突跳，不是固定物理时间步长。最小化恢复时重置计时基准。

## 生命周期

应用销毁时先 LayerStack::Clear，执行 OnDetach；此时 Application 单例与上下文仍可用。随后清除单例并释放窗口。最后一个窗口释放时调用 glfwTerminate。

窗口/应用 API 在主线程使用。遍历 Layer 时不要增删 Layer；需要时应增加延迟操作队列。

## 验收

1. 普通运行显示深蓝色窗口，不再三帧退出。
2. 改变尺寸，控制台显示 resize，标题随后更新尺寸。
3. 按下和释放按键出现日志；长按时 repeat 为 true。
4. 输入字符出现 Unicode 码点；按钮和滚轮有独立事件。
5. 移动鼠标，标题坐标变化；最小化恢复后继续运行。
6. Esc 或 X 退出，Layer 卸载时窗口仍然有效。

窗口自动测试验证真实上下文、缩放回调、Present、关闭、异常转发、清理和重新初始化；键鼠行为和视觉外观需手动验收。

## 参考

- [GLFW 窗口文档](https://www.glfw.org/docs/latest/window_guide.html)
- [GLFW 输入文档](https://www.glfw.org/docs/latest/input_guide.html)
- 视频主题：Window Abstraction and GLFW、Window Events、Modern OpenGL。
- 本机 Hazel 对照：Hazel/src/Hazel/Core/Window.* 和平台窗口实现。
