# GLAD、ImGui 与 UI 输入拦截

## 对应教程

对应原版 Game Engine 系列的 Modern OpenGL / GLAD、ImGui、ImGui Events。Input Polling、Shader/Buffer 和三角形尚未在本阶段实现。

## 1. GLAD

GLFW 创建并绑定 OpenGL 上下文后，GLFWWindow 调用 gladLoadGL(glfwGetProcAddress)，检查返回值与 GLAD_GL_VERSION_3_3。加载失败时清理原生窗口并抛出异常。

本项目使用 GLAD 2：头文件是 glad/gl.h，初始化函数是 gladLoadGL。教程旧版 GLAD 1 的 glad/glad.h 与 gladLoadGLLoader 不能直接混用。

vendor/glad 内保留由官方 2.0.8 生成器生成的 OpenGL 3.3 Core C 源码和头文件，普通构建无需网络或 Python。Windows 的 opengl32 本身只导出较老的入口，GLAD 通过上下文相关地址查询加载现代函数。

## 2. ImGui 生命周期

Application 创建 ImGuiLayer 并交给 LayerStack 的 Overlay 区管理；m_ImGuiLayer 只借用该对象，不额外持有所有权。

- OnAttach：创建 ImGui 上下文、设置样式、初始化 GLFW 和 OpenGL3 后端。
- Begin：OpenGL3_NewFrame、GLFW_NewFrame、ImGui::NewFrame。
- Layer::OnImGuiRender：每个 Layer 提交 UI 控件。
- End：ImGui::Render，OpenGL3 后端提交生成的顶点和绘制命令。
- OnDetach：关闭后端、恢复 GLFW 原有回调、销毁 UI 上下文。

后端退出必须发生在窗口销毁之前。初始化中途失败也会清理已创建的部分，OnDetach 可重复调用。

OpenGL3Backend.cpp 是项目桥接编译单元：包含 GLAD，并令官方 ImGui 后端使用这套函数表，不改写第三方源码。

## 3. 主循环顺序

```
PollEvents → 判断关闭/最小化 → 计算 dt
    → Window::BeginFrame 清屏
    → ImGuiLayer::Begin
    → Layer::OnUpdate
    → Layer::OnImGuiRender
    → ImGuiLayer::End 绘制 UI
    → Window::Present 交换缓冲区
```

背景色控件修改 Window 的颜色值，下一帧 BeginFrame 使用新颜色。不能把清屏放回 Present，否则会擦掉游戏与 UI 的绘制结果。

## 4. 输入隔离

GLFW 后端初始化的 install_callbacks=true 会保存并串联引擎原有回调。无论 UI 是否捕获输入，后端都必须收到事件。

Application 优先处理 close，然后调用 ImGuiLayer::OnEvent 检查 WantCaptureMouse/WantCaptureKeyboard，满足对应事件类别时设置 Handled。尚未消费的事件才反向传给客户端 Overlay 和普通 Layer。即使客户端后来 PushOverlay，UI 捕获也不会被绕过。

WantCapture 标志来自 ImGui 最新已处理帧；窗口事件在 NewFrame 前到达时使用该状态，不靠简单的鼠标坐标范围代替 ImGui 捕获逻辑。输入框聚焦后 Esc 通常交给 UI，点击背景取消焦点后再用 Esc 退出；窗口 X 与退出按钮独立于游戏按键。

调试复选框可关闭拦截，但不关闭 UI 接收输入。此时 UI 和游戏可能同时响应，方便观察区别。

## 5. Sandbox 面板

MyEngine Debug 显示 FPS、帧时间、窗口尺寸；Background 调整背景；Input test 验证文本输入；Game received 统计真正传到游戏层的键鼠事件；Show ImGui demo 展示官方示例；Exit application 请求正常退出。

默认字体不含中文，因此界面标签用英文。项目自有代码包含中文说明，MSVC 编译要求 /utf-8 会传递给使用引擎头文件的目标。

## 6. 代码改动位置

| 文件 | 作用 |
|---|---|
| CMakeLists.txt、Engine/CMakeLists.txt | GLAD/ImGui 依赖、C/C++ 运行库、集成测试 |
| vendor/glad、vendor/imgui | 可离线构建的第三方源文件及许可证 |
| Engine/src/Platform/GLFWWindow.cpp | GLAD 初始化、帧开始清屏、颜色和原生句柄接口 |
| Engine/include/MyEngine/Core/Window.h | BeginFrame、ClearColor、NativeHandle |
| Engine/include/MyEngine/Core/Layer.h | OnImGuiRender 钩子 |
| Engine/include/MyEngine/ImGui/ImGuiLayer.h | UI 层接口与生命周期状态 |
| Engine/src/ImGui/ImGuiLayer.cpp | UI 初始化、绘制、释放和输入拦截 |
| Engine/src/ImGui/OpenGL3Backend.cpp | ImGui OpenGL 后端与 GLAD 桥接 |
| Engine/include/MyEngine/Core/Application.h、Engine/src/Core/Application.cpp | 管理 UI Overlay、主循环调度和事件优先级 |
| Sandbox/src/SandboxApp.cpp | 可交互调试面板和游戏事件计数 |
| Engine/tests/WindowSmokeTests.cpp | 实际调用现代 VAO 函数验证 GLAD |
| Engine/tests/ImGuiIntegrationTests.cpp | GPU 像素与 UI 输入集成验证 |

## 7. 验证方法

```powershell
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
.\build\Engine\Debug\WindowSmokeTests.exe
.\build\Engine\Debug\ImGuiIntegrationTests.exe
.\build\Sandbox\Debug\Sandbox.exe --smoke-test
```

窗口测试可用 -DMYENGINE_WINDOW_TESTS=ON 注册进 CTest，需要桌面与显卡驱动。

集成测试创建真实 OpenGL 上下文、读取后缓冲像素确认 UI 已绘制，调用 GLFW 实际注册的回调链注入合成鼠标/键盘/文字，验证 UI 与客户端 Overlay 的输入隔离、关闭拦截后恢复传播、取消焦点、背景色控制和退出按钮。合成输入使用坐标推断悬停，不依赖真实鼠标位置；不是自动操控真实键鼠。

手动运行 Sandbox 可体验真实鼠标悬停、颜色编辑、输入框聚焦、关闭和最小化恢复。

## 参考

- [GLAD 官方项目](https://github.com/Dav1dde/glad)
- [Dear ImGui FAQ：输入捕获](https://github.com/ocornut/imgui/blob/master/docs/FAQ.md#q-how-can-i-tell-whether-to-dispatch-mousekeyboard-to-dear-imgui-or-my-application)
