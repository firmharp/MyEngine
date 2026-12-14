# 第一阶段架构调整 渲染快照与场景渲染器

## 备份

改造前的完整源码、vendor、Sandbox 资源和文档已保存为本地 Git 提交
`be618c0`，标签为 `backup/pre-render-snapshot`。build 按原 .gitignore 排除。
另外将 build/Sandbox/Debug/Sandbox.scene 原样复制到
backups/pre-render-snapshot/Sandbox.scene，并补入提交 `217e0c6`，完整备份标签为
`backup/pre-render-snapshot-complete`。恢复用户场景时，在确认不会覆盖新编辑结果后，
可将该副本复制回程序工作目录中的 Sandbox.scene。
可以用 `git show backup/pre-render-snapshot:Sandbox/src/SandboxApp.cpp` 查看原文件，
或用 `git diff backup/pre-render-snapshot -- Engine Sandbox` 对照此次修改。

## 本阶段范围

仍使用单线程、OpenGL 3.3 和原有 Phong 光照。相机控制、Play/Stop、脚本和物理
更新仍由 GameLayer 协调。本阶段建立数据提取与绘制边界；没有启用渲染线程，
也没有提前更换材质系统、Scene 容器或物理行为。

当前每帧执行过程：

```text
Application::Run
  GameLayer::OnUpdate
    更新运行时脚本/物理，或编辑器相机
    选择编辑场景或运行时场景，以及相应相机
    RenderSnapshot::Capture
      复制相机、方向光、清屏颜色和每个可绘制实体的模型矩阵
      保存 EntityID 并共享只读 Model 资源
    SceneRenderer::Render
      使用快照设置 Shader、绘制到 Framebuffer
      返回本帧 SceneRenderResult
  GameLayer::OnImGuiRender
    显示离屏颜色纹理
    读取拾取整数，通过本帧结果查询 EntityID
  ImGuiLayer::End 与窗口 Present
```

## 文件职责

| 文件 | 职责 |
| --- | --- |
| Engine/include/MyEngine/Renderer/RenderSnapshot.h | RenderCamera、灯光/绘制配置、RenderItem、只读快照接口 |
| Engine/src/Renderer/RenderSnapshot.cpp | Capture 读取场景，按值复制动态数据，跳过无模型实体 |
| Engine/include/MyEngine/Renderer/SceneRenderer.h | 渲染器及带帧编号的拾取结果接口 |
| Engine/src/Renderer/SceneRenderer.cpp | Shader 管理、绘制、拾取编号生成、恢复帧缓冲与 viewport |
| Sandbox/src/SandboxApp.cpp | 从直接绘制改为提取快照并调用渲染器，保留相机/交互/运行时逻辑 |
| Engine/tests/RenderSnapshotTests.cpp | 真实模型、真实 GPU、像素拾取和快照隔离测试 |

新增头文件和源文件已加入 Engine/CMakeLists.txt，IDE 会显示目录结构。
Sandbox 不再直接 include 或链接 Assimp/stb；导入和纹理由引擎内部负责。

## 快照的所有权

`RenderSnapshot::Capture` 返回独立值对象，只提供 const 访问接口。
相机、灯光、模型矩阵等按值复制，没有保存 Scene、Entity 或组件的裸指针。
修改或删除原实体，不会改变已提取的数据。模型通过 `shared_ptr<const Model>`
共享，避免每帧复制顶点和贴图，同时保证快照消费期间资源存活。

Capture 期间必须保证场景没有被其他线程修改。发布后不能修改或重新赋值正在被
消费者使用的快照；本类不提供线程同步。当前 Model 的最终析构仍会释放 OpenGL
对象，所以快照和最后一份模型引用仍须在有效上下文存活期间释放。后续引入线程时，
还要补资源句柄、渲染线程销毁、帧队列和可变材质参数的快照或版本管理。

## 拾取与运行模式

拾取纹理保存快照 Items 中的连续 int 下标，不直接截断 64 位 EntityID。
SceneRenderResult 保存相同顺序的 EntityID 和帧编号；ResolvePickIndex 对背景、
负数或越界返回 0。Play 禁用拾取，空场景也会清空原来的拾取像素。
新建/加载场景、Play/Stop 时清空旧映射，避免旧画面选中另一场景中的同号实体。
点击后仍检查该 ID 在当前 Scene 中是否存在，以处理本帧 UI 刚删除实体的情况。

Gizmo 使用快照中的 Projection * View，与本次输出图像对应。
当前结果只配套一个同步绘制的视口；多线程/多视口阶段需进一步加入会话版本和
目标标识，不能让不同画面共用一个可变的全局拾取映射。

## 构建与验证

在仓库根目录执行：

```powershell
cmake --build build --config Debug --parallel 4
ctest --test-dir build -C Debug --output-on-failure
.\build\Engine\Debug\RenderSnapshotTests.exe .\Sandbox\assets
Push-Location .\build\Sandbox\Debug
.\Sandbox.exe --smoke-test
Pop-Location
```

RenderSnapshotTests 会短暂创建窗口，需要 OpenGL 3.3 驱动。配置
`-DMYENGINE_WINDOW_TESTS=ON` 后，它与已有窗口/ImGui 测试一起注册到 CTest。
测试覆盖：修改/删除原场景后的旧快照绘制、新快照反映新状态、模型生命周期、
非模型实体过滤、运行模式禁用拾取、空帧清理及绘制目标/viewport 恢复。

下一步可独立提取 EditorCamera，再提取 SceneRuntime 和脚本注册边界。

本次实际验证通过：完整 Debug 构建、默认 CTest 单元测试、RenderSnapshotTests、
WindowSmokeTests、ImGuiIntegrationTests，以及 Sandbox --smoke-test。
没有进行人工拖动坐标轴或点击 Play/Stop 的 UI 验收；现有单元测试覆盖运行时副本和
Jolt 物理行为，新集成测试覆盖运行模式关闭拾取。
