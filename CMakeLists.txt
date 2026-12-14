cmake_minimum_required(VERSION 3.24)

cmake_policy(SET CMP0141 NEW)
project(MyEngine VERSION 0.1.0 LANGUAGES C CXX)

# C 加载器和 C++ 引擎使用一致的 MSVC 动态运行库，避免 Debug 链接库冲突。
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 提供 BUILD_TESTING 开关及 CTest 测试管理。
include(CTest)

# 只编译第三方 GLFW 库，关闭其示例、测试、文档和安装规则。
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(vendor/glfw)
find_package(OpenGL REQUIRED)
add_subdirectory(vendor/glad)
add_subdirectory(vendor/imgui)
add_subdirectory(vendor/glm)
add_subdirectory(vendor/stb)
add_subdirectory(vendor/assimp)
# Jolt 5.0.0 来自本机 Hazel 的第三方源码，沿用引擎的 MSVC 动态运行库。
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(GENERATE_DEBUG_SYMBOLS OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(CMAKE_POLICY_DEFAULT_CMP0177 NEW)
add_subdirectory(vendor/jolt/Build EXCLUDE_FROM_ALL)
unset(CMAKE_POLICY_DEFAULT_CMP0177)
if(MSVC)
    # Jolt 的并行编译使用嵌入式调试信息，避免多个编译进程竞争 PDB。
    set_property(TARGET Jolt PROPERTY MSVC_DEBUG_INFORMATION_FORMAT Embedded)
endif()

# 先定义引擎库，再定义链接它的游戏客户端。
add_subdirectory(Engine)
add_subdirectory(Sandbox)
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT Sandbox)
