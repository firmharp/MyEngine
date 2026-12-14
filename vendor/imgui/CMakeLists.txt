# 保留第三方源码，项目自己的桥接文件负责让 OpenGL 后端使用同一个 GLAD。
set(IMGUI_HEADERS
    imgui.h imgui_internal.h imconfig.h
    imstb_rectpack.h imstb_textedit.h imstb_truetype.h
    backends/imgui_impl_glfw.h
    backends/imgui_impl_opengl3.h
    backends/imgui_impl_opengl3_loader.h
)
add_library(imgui STATIC
    ${IMGUI_HEADERS}
    imgui.cpp imgui_draw.cpp imgui_tables.cpp imgui_widgets.cpp imgui_demo.cpp
    backends/imgui_impl_glfw.cpp
    ../../Engine/src/ImGui/OpenGL3Backend.cpp
)
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" PREFIX "Header Files" FILES ${IMGUI_HEADERS})
target_include_directories(imgui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(imgui PRIVATE glfw glad OpenGL::GL)
target_compile_definitions(imgui PRIVATE GLFW_INCLUDE_NONE)
if(MSVC)
    target_compile_options(imgui PRIVATE /utf-8)
endif()
