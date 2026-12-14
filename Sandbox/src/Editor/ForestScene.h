// 文件职责：声明森林默认场景及其编辑器和基准镜头起点。
#pragma once

#include <MyEngine/Scene/Scene.h>

namespace Sandbox {
    inline constexpr glm::vec3 ForestViewPosition{-0.45F, 0.40F, 26.0F};
    MyEngine::Scene CreateForestScene(const std::filesystem::path& assets,
        const std::shared_ptr<const MyEngine::Model>& backpack);
}
