# GLM 是头文件库，不需要编译源文件或生成静态库。
add_library(myengine_glm INTERFACE)

# 提供一个明确的依赖名称。
add_library(MyEngine::GLM ALIAS myengine_glm)

# 使用者包含 <glm/glm.hpp> 时，从这个目录开始查找。
target_include_directories(myengine_glm INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}"
)