# MyEngine

MyEngine 是一个用于学习游戏引擎架构的 C++20 项目，学习路线参考 The Cherno 的 Hazel 系列。`Engine` 编译为静态库，`Sandbox` 提供基于 Dear ImGui 的三维场景编辑器和运行时。

## 当前功能

- **编辑器与场景** · 停靠布局、实体和材质编辑、资源浏览、视口拾取、变换手柄、场景保存和加载。Play 使用独立的场景副本，Stop 返回编辑场景。
- **渲染** · OpenGL 3.3 前向渲染、PBR、HDR、法线贴图、IBL、反射探针、方向光／点光／聚光灯阴影、PCF、PCSS、方向光 CSM、程序天空、高度雾、Bloom、SSAO、4× MSAA 和镜面抗锯齿。
- **可见性** · 场景快照、线性 AABB 视锥剔除和 BVH。编辑器提供剔除模式切换和性能统计。
- **动画与物理** · 骨骼动画导入、GPU 蒙皮、动画混合、状态机和动画预览。Jolt 提供刚体、地形碰撞和角色控制。

Sandbox 默认打开一片带小径和贴地雾的森林。可以在场景层级添加反射探针，再在 Inspector 中点击 **Bake Reflection Probe**。场景文件保存探针设置，烘焙结果在当前会话中使用。

## 构建与运行

当前随仓库提供的 Assimp 预编译库适用于 Windows x64 和 MSVC。需要 CMake 3.24 或更新版本、Visual Studio 的 **使用 C++ 的桌面开发** 工作负载，以及支持 OpenGL 3.3 的显卡驱动。

在 PowerShell 中运行：

```powershell
git clone https://github.com/firmharp/MyEngine.git
Set-Location MyEngine
cmake -S . -B build -A x64
cmake --build build --config Debug --parallel
ctest --test-dir build -C Debug --output-on-failure

Push-Location .\build\Sandbox\Debug
.\Sandbox.exe
Pop-Location
```

CMake 会把 `assets` 和运行所需的 Assimp DLL 放到可执行文件目录。使用 Visual Studio 时，打开 `build` 中生成的解决方案，启动 `Sandbox`。

## 验证与性能对比

启用需要桌面 OpenGL 上下文的集成测试：

```powershell
cmake -S . -B build -A x64 -DMYENGINE_WINDOW_TESTS=ON
cmake --build build --config Debug --parallel
ctest --test-dir build -C Debug --output-on-failure
```

对比同一段森林镜头下关闭剔除、线性 AABB 和 BVH 的运行结果：

```powershell
Push-Location .\build\Sandbox\Debug
.\ForestBenchmark.exe assets
Pop-Location
```

## 项目文档

- [学习路线](docs/LEARNING_ROADMAP.md)
- [渲染快照与渲染器的职责](docs/RENDER_SNAPSHOT_REFACTOR.md)
- [骑士模型来源](Sandbox/assets/models/kaykit-knight/CREDITS.md)
- [背包模型来源](Sandbox/assets/models/backpack/source_attribution.txt)
