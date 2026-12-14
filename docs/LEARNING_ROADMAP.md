# MyEngine 学习与开发路线

## 资料定位

- 主课程：The Cherno 的 Game Engine 系列  
  https://www.youtube.com/playlist?list=PLlrATfBNZ98dC-V-N3m0Go4deliWHPFwT
- 官方公开源码：  
  https://github.com/TheCherno/Hazel
- 本机架构参考：`D:\game_engine\Hazel`

本机代码是 Studio Cherno 的 Hazel 2024.1 版本，当前处于 `Hazel-2024.1` detached HEAD。它远比视频早期版本复杂，适合回答“成熟系统后来怎样演化”，不适合直接作为逐集代码答案。

## 路线与验收标准

### M0：引擎骨架（已完成）

视频主题：Project Setup、Entry Point、Logging、Event System、Layers。

本机对照：

- `Hazel/src/Hazel/EntryPoint.h`
- `Hazel/src/Hazel/Core/Application.*`
- `Hazel/src/Hazel/Core/Events/`
- `Hazel/src/Hazel/Core/Layer*`

要掌握：静态库与客户端边界、所有权、事件分发、主循环。

验收：Sandbox 启动，Layer 收到 resize 事件，第三帧通过 close 事件正常退出；单元测试通过。

### M1：平台和窗口（已实现）

实现说明见 [M1_WINDOW_AND_EVENTS.md](M1_WINDOW_AND_EVENTS.md)。默认运行已改为真实窗口常驻，三帧退出演示由 --smoke-test 两秒自动退出测试替代。

视频主题：Window Abstraction and GLFW、Window Events、Modern OpenGL/GLAD。

计划：

- 引入 GLFW，但把 GLFW 类型限制在平台实现中。
- 定义 `Window` 接口和 Windows/GLFW 实现。
- 把键盘、鼠标、resize、close 回调转换成引擎事件。
- 创建 OpenGL 上下文并验证版本。

验收：可打开空白窗口、调整大小、点击关闭；Sandbox 不直接包含 GLFW 头文件。

### M2：输入、ImGui 与可调试性

GLAD、ImGui 和 UI 输入拦截已实现，见 [M2_GLAD_IMGUI.md](M2_GLAD_IMGUI.md)。输入轮询接口和测试对象移动仍是后续任务，本次只完成前述 1–3 步。

视频主题：ImGui、ImGui Events、Input Polling、Key/Mouse Codes。

计划：输入查询、ImGui overlay、断言、基础 CPU 计时器。

验收：调试面板显示 FPS/帧时间，键盘移动一个测试对象，UI 捕获输入时游戏层不响应。

### M3：渲染抽象与第一个三角形

视频主题：Rendering Architecture、Render Commands、Buffers、Shaders、Vertex Arrays、Orthographic Camera。

计划：先只支持 OpenGL，但 API 不向 Sandbox 泄露；实现 Buffer、VertexArray、Shader、RenderCommand、Camera。

验收：通过引擎 API 绘制彩色三角形和四边形，窗口缩放后画面正确。

### M4：2D Renderer

视频主题：2D Renderer、Batch Rendering、Textures、SubTextures、Cameras。

计划：批渲染 Quad、纹理图集、相机控制、统计信息。

验收：单次批次绘制至少 1,000 个 sprite，并显示 draw-call 数量。

### M5：场景、ECS 与序列化

视频主题：Scene、Entity、Components、EnTT、YAML Serialization。

计划：Entity/Component、Transform/Sprite/Camera、场景保存加载。

验收：保存一个场景，重启后恢复实体、位置、颜色和纹理。

### M6：编辑器和小游戏闭环

视频主题：Docking、Viewport、Scene Hierarchy、Properties、Play/Edit mode。

计划：编辑器 viewport、层级面板、属性面板、场景播放；制作一个 Breakout 或简化俯视射击游戏。

验收：不改 C++ 也能在编辑器中调整关卡；可导出并运行小游戏。

## 每个学习单元的工作法

1. 先看视频，写下模块职责和边界，不抄实现。
2. 只阅读本机 Hazel 对应的 2–4 个文件，找出成熟版与视频版的差异。
3. 在 MyEngine 中写最小实现。
4. 添加测试或可视化 demo，证明模块行为。
5. 记录一个“我为什么这样设计”的决定，再进入下一单元。

## 暂不加入的内容

Vulkan、多线程渲染、C# 脚本、复杂资产管线、3D 物理和编辑器热重载都先延后。它们不是不重要，而是会阻断第一个 2D 游戏闭环。
