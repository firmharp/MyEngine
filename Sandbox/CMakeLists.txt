# Sandbox 是实际可执行程序，main 通过 EntryPoint.h 进入 SandboxApp.cpp。
add_executable(Sandbox
    src/SandboxApp.cpp
    src/Editor/AnimationPreview.h
    src/Editor/AnimationPreview.cpp
    src/Editor/AnimatorInspector.h
    src/Editor/AnimatorInspector.cpp
    src/Editor/DefaultScene.h
    src/Editor/DefaultScene.cpp
    src/Editor/ForestScene.h
    src/Editor/ForestScene.cpp
    src/Editor/EditorGizmos.h
    src/Editor/EditorGizmos.cpp
    src/Editor/EditorCamera.h
    src/Editor/EditorCamera.cpp
    src/Editor/EditorDockspace.h
    src/Editor/EditorDockspace.cpp
)
# GLSL 在运行时由 OpenGL 编译；在 VS 中按目录展示，不交给 C++/HLSL 编译器。
file(GLOB_RECURSE SANDBOX_SHADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/*.vert"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/*.frag"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/*.glsl"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/*.geom"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/*.tesc"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/*.tese"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders/*.comp")
target_sources(Sandbox PRIVATE ${SANDBOX_SHADERS})
set_source_files_properties(${SANDBOX_SHADERS} PROPERTIES HEADER_FILE_ONLY TRUE)
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders" PREFIX "Shaders" FILES ${SANDBOX_SHADERS})
# 资源导入与纹理上传由引擎封装，客户端不直接依赖 Assimp/stb 头文件。
target_link_libraries(Sandbox PRIVATE MyEngine)
myengine_deploy_assimp(Sandbox)

# 每次构建 Sandbox 都同步资源，新增或修改贴图时不必先修改 C++ 触发重新链接。
add_custom_target(SandboxAssets
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:Sandbox>/assets"
    COMMENT "Deploying Sandbox assets"
    VERBATIM
)
add_dependencies(Sandbox SandboxAssets)
# Visual Studio 运行时以 exe 目录为工作目录，可直接读取 assets/...。
set_property(TARGET Sandbox PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:Sandbox>")
if(MSVC)
    target_compile_options(Sandbox PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(Sandbox PRIVATE -Wall -Wextra -Wpedantic)
endif()

# 需要真实 OpenGL 上下文的编辑器场景与标记测试。
if(BUILD_TESTING)
    add_executable(ForestBenchmark tools/ForestBenchmark.cpp
        src/Editor/DefaultScene.cpp src/Editor/ForestScene.cpp)
    target_link_libraries(ForestBenchmark PRIVATE MyEngine glad)
    myengine_deploy_assimp(ForestBenchmark)
    add_dependencies(ForestBenchmark SandboxAssets)
    set_property(TARGET ForestBenchmark PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:ForestBenchmark>")

    add_executable(EditorSceneTests
        tests/EditorSceneTests.cpp
        src/Editor/DefaultScene.cpp
        src/Editor/EditorCamera.cpp
        src/Editor/EditorGizmos.cpp)
    target_link_libraries(EditorSceneTests PRIVATE MyEngine glad)
    myengine_deploy_assimp(EditorSceneTests)
    if(MYENGINE_WINDOW_TESTS)
        add_test(NAME MyEngine.EditorScene COMMAND EditorSceneTests "${CMAKE_CURRENT_SOURCE_DIR}/assets")
        set_tests_properties(MyEngine.EditorScene PROPERTIES TIMEOUT 30)
    endif()
endif()
