# 将 stb_image 的实现单独编译成静态库。
add_library(myengine_stb STATIC
    stb_image.cpp
    stb_image.h
)

add_library(MyEngine::STB ALIAS myengine_stb)

# 使用者可以通过 <stb_image.h> 包含它。
target_include_directories(myengine_stb PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

if(MSVC)
    target_compile_options(myengine_stb PRIVATE /utf-8)
endif()