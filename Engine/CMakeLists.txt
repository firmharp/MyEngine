# 显式列出头文件供 IDE 展示；头文件不会作为独立编译单元编译。
set(MYENGINE_HEADERS
    include/MyEngine/Core/Application.h
    include/MyEngine/Core/EntryPoint.h
    include/MyEngine/Core/Input.h
    include/MyEngine/Core/KeyCodes.h
    include/MyEngine/Core/Layer.h
    include/MyEngine/Core/LayerStack.h
    include/MyEngine/Core/Log.h
    include/MyEngine/Core/Timestep.h
    include/MyEngine/Core/Window.h
    include/MyEngine/Core/Events/ApplicationEvent.h
    include/MyEngine/Core/Events/Event.h
    include/MyEngine/Core/Events/KeyEvent.h
    include/MyEngine/Core/Events/MouseEvent.h
    include/MyEngine/ImGui/ImGuiLayer.h
    include/MyEngine/Renderer/Shader.h
    include/MyEngine/Renderer/Mesh.h
    include/MyEngine/Renderer/Texture2D.h
    include/MyEngine/Renderer/Material.h
    include/MyEngine/Renderer/Model.h
    include/MyEngine/Animation/Animator.h
    include/MyEngine/Animation/AnimationPlayer.h
    include/MyEngine/Animation/AnimationStateMachine.h
    include/MyEngine/Terrain/Terrain.h
    include/MyEngine/Renderer/ShadowMap.h
    include/MyEngine/Renderer/Framebuffer.h
    include/MyEngine/Renderer/RenderSnapshot.h
    include/MyEngine/Renderer/CascadedShadows.h
    include/MyEngine/Renderer/SceneRenderer.h
    include/MyEngine/Renderer/EnvironmentLighting.h
    include/MyEngine/Renderer/ToneMapPass.h
    include/MyEngine/Renderer/BloomPass.h
    include/MyEngine/Renderer/SSAOPass.h
    include/MyEngine/Scene/Scene.h
    include/MyEngine/Scene/SceneRuntime.h
    include/MyEngine/Scene/NativeScript.h
    include/MyEngine/Scene/SceneSerializer.h
    include/MyEngine/Physics/PhysicsWorld.h
    include/MyEngine/Physics/PlayerController.h
)

# 引擎编译为静态库，客户端链接此目标；GLFW 实现保留在引擎内部。
add_library(MyEngine STATIC
    ${MYENGINE_HEADERS}
    src/Core/Application.cpp
    src/Core/LayerStack.cpp
    src/Core/Log.cpp
    src/Platform/GLFWWindow.cpp
    src/Platform/GLFWInput.cpp
    src/Platform/OpenGLShader.cpp
    src/Platform/OpenGLMesh.cpp
    src/Platform/OpenGLTexture2D.cpp
    src/Platform/OpenGLShadowMap.cpp
    src/Platform/OpenGLFramebuffer.cpp
    src/Platform/OpenGLToneMapPass.cpp
    src/Platform/OpenGLBloomPass.cpp
    src/Platform/OpenGLSSAOPass.cpp
    src/Platform/OpenGLFullscreenState.h
    src/Platform/OpenGLEnvironmentLighting.cpp
    src/Renderer/Model.cpp
    src/Animation/Animator.cpp
    src/Animation/AnimationPlayer.cpp
    src/Animation/AnimationStateMachine.cpp
    src/Terrain/Terrain.cpp
    src/Renderer/RenderSnapshot.cpp
    src/Renderer/CascadedShadows.cpp
    src/Renderer/SceneRenderer.cpp
    src/Renderer/SceneVisibility.h
    src/Renderer/SceneVisibility.cpp
    src/Renderer/DrawModelPart.h
    src/Scene/Scene.cpp
    src/Scene/SceneRuntime.cpp
    src/Scene/SceneSerializer.cpp
    src/Physics/PhysicsWorld.cpp
    src/ImGui/ImGuiLayer.cpp
)
# 在解决方案资源管理器中保留 include / src 下的实际目录结构。
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/include" PREFIX "Header Files" FILES ${MYENGINE_HEADERS})
get_target_property(MYENGINE_SOURCES MyEngine SOURCES)
list(FILTER MYENGINE_SOURCES INCLUDE REGEX "^src/")
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" PREFIX "Source Files" FILES ${MYENGINE_SOURCES})
# 客户端可在 OnImGuiRender 使用 ImGui；GLFW 和 GLAD 仍属于底层实现。
target_link_libraries(MyEngine
    PUBLIC
        imgui
        MyEngine::GLM
    PRIVATE
        glfw
        glad
        OpenGL::GL
        MyEngine::STB
        MyEngine::Assimp
        Jolt
)
target_compile_definitions(MyEngine PRIVATE GLFW_INCLUDE_NONE)
if(WIN32)
    target_link_libraries(MyEngine PRIVATE Wtsapi32)
endif()

# PUBLIC 把公开头文件目录和 C++20 要求传递给 Sandbox 等使用者。
target_include_directories(MyEngine
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(MyEngine PUBLIC cxx_std_20)

# 中文头文件会被客户端与测试共同包含，因此编码要求必须传递给使用者。
if(MSVC)
    target_compile_options(MyEngine PUBLIC /utf-8)
    target_compile_options(MyEngine PRIVATE /W4 /permissive-)
else()
    target_compile_options(MyEngine PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
    add_executable(MyEngineTests tests/EventAndLayerTests.cpp)
    target_link_libraries(MyEngineTests PRIVATE MyEngine)
    myengine_deploy_assimp(MyEngineTests)
    add_test(NAME MyEngine.UnitTests COMMAND MyEngineTests)
    add_executable(WindowSmokeTests tests/WindowSmokeTests.cpp)
    target_link_libraries(WindowSmokeTests PRIVATE MyEngine glad)
    myengine_deploy_assimp(WindowSmokeTests)
    add_executable(ImGuiIntegrationTests tests/ImGuiIntegrationTests.cpp)
    target_link_libraries(ImGuiIntegrationTests PRIVATE MyEngine glad glfw)
    myengine_deploy_assimp(ImGuiIntegrationTests)
    target_compile_definitions(ImGuiIntegrationTests PRIVATE GLFW_INCLUDE_NONE)
    add_executable(RenderSnapshotTests tests/RenderSnapshotTests.cpp)
    target_link_libraries(RenderSnapshotTests PRIVATE MyEngine glad)
    myengine_deploy_assimp(RenderSnapshotTests)
    set_property(TARGET RenderSnapshotTests PROPERTY VS_DEBUGGER_COMMAND_ARGUMENTS
        "\"${PROJECT_SOURCE_DIR}/Sandbox/assets\"")
    # 窗口测试需要桌面和 OpenGL 驱动，默认不加入 CTest，按需开启。
    option(MYENGINE_WINDOW_TESTS "Register desktop window smoke test" OFF)
    if(MYENGINE_WINDOW_TESTS)
        add_test(NAME MyEngine.WindowSmoke COMMAND WindowSmokeTests)
        set_tests_properties(MyEngine.WindowSmoke PROPERTIES TIMEOUT 15)
        add_test(NAME MyEngine.ImGuiIntegration COMMAND ImGuiIntegrationTests)
        set_tests_properties(MyEngine.ImGuiIntegration PROPERTIES TIMEOUT 20)
        add_test(NAME MyEngine.RenderSnapshot COMMAND RenderSnapshotTests
            "${PROJECT_SOURCE_DIR}/Sandbox/assets")
        set_tests_properties(MyEngine.RenderSnapshot PROPERTIES TIMEOUT 20)
    endif()
endif()
