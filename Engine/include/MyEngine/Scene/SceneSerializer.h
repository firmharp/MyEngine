// 文件职责：声明场景文件保存和加载接口，将实体组件及资源路径持久化。
// 对外隐藏格式版本、数据校验、共享资源恢复和写入失败清理等具体逻辑。

#pragma once

#include <MyEngine/Scene/Scene.h>

#include <filesystem>

namespace MyEngine {

    class SceneSerializer
    {
    public:
        static void Save(const Scene& scene, const std::filesystem::path& path);

        // 加载模型会创建 GPU 对象，需要在 OpenGL 上下文所在的线程调用。
        // 环境只恢复路径和设置，由调用方通过 SceneRenderer 加载或复用环境纹理。
        [[nodiscard]] static Scene Load(const std::filesystem::path& path);
    };

} // namespace MyEngine
