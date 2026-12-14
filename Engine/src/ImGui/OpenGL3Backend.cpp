// 文件职责：作为 ImGui 官方 OpenGL3 后端的编译桥接文件，指定复用引擎已有的 GLAD 加载器。
// 通过包含官方实现接入后端，避免为此直接修改第三方 ImGui 源文件。

// 后端直接使用引擎的 GLAD 函数表，避免同时初始化另一套 OpenGL 加载器。
// 以桥接编译单元包含官方后端实现，不修改第三方文件本身。
#include <glad/gl.h>
#define IMGUI_IMPL_OPENGL_LOADER_CUSTOM
#include <backends/imgui_impl_opengl3.cpp>
