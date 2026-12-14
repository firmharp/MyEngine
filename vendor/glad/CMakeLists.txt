# 官方生成的 GLAD 2 加载器；不需要用户安装 Python 或在构建时联网。
set(GLAD_HEADERS include/glad/gl.h include/KHR/khrplatform.h)
add_library(glad STATIC src/gl.c ${GLAD_HEADERS})
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/include" PREFIX "Header Files" FILES ${GLAD_HEADERS})
target_include_directories(glad PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
