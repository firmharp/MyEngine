# 本机 Hazel 提供的同一套头文件、导入库和 DLL，不能与旧项目的另一版本混用。
# 当前预编译包仅支持 Windows x64 / MSVC。
if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Bundled Assimp requires Windows x64 with MSVC")
endif()

add_library(myengine_assimp SHARED IMPORTED GLOBAL)
add_library(MyEngine::Assimp ALIAS myengine_assimp)

# .lib 供链接器使用，.dll 在程序启动/运行时使用，两者缺一不可。
set_target_properties(myengine_assimp PROPERTIES
    IMPORTED_CONFIGURATIONS "Debug;Release"
    IMPORTED_IMPLIB_DEBUG "${CMAKE_CURRENT_SOURCE_DIR}/bin/windows/Debug/assimp-vc143-mtd.lib"
    IMPORTED_LOCATION_DEBUG "${CMAKE_CURRENT_SOURCE_DIR}/bin/windows/Debug/assimp-vc143-mtd.dll"
    IMPORTED_IMPLIB_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/bin/windows/Release/assimp-vc143-mt.lib"
    IMPORTED_LOCATION_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/bin/windows/Release/assimp-vc143-mt.dll"
    MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release
    MAP_IMPORTED_CONFIG_MINSIZEREL Release
    INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/include"
    INTERFACE_COMPILE_DEFINITIONS ASSIMP_DLL
)

# 使用生成器表达式按配置选择 DLL，复制到指定可执行文件旁边。
function(myengine_deploy_assimp target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:MyEngine::Assimp>"
            "$<TARGET_FILE_DIR:${target}>"
        COMMENT "Deploying Assimp runtime for ${target}"
        VERBATIM
    )
endfunction()
