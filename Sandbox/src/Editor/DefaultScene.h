// 文件职责：声明编辑器新建灯光的预设数据以及默认场景创建入口。
// 默认场景包含地面、动态背包、方向光、主相机和 IBL 测试球。

#pragma once
#include <MyEngine/Scene/Scene.h>

namespace MyEngine { struct PlayerSettings; }

namespace Sandbox {
    struct EditorLightPreset
    {
        MyEngine::TransformComponent Pose;
        MyEngine::LightComponent Light;
    };
    EditorLightPreset CreateEditorLightPreset(MyEngine::LightType type);
    // 与 Jolt 胶囊使用相同尺寸，模型原点位于脚底。
    std::shared_ptr<const MyEngine::Model> CreatePlayerCapsuleModel(const MyEngine::PlayerSettings& player);
    // 新启动的编辑场景；Play 会复制它，Stop 后回到原始摆放。
    MyEngine::Scene CreateDefaultScene(std::shared_ptr<const MyEngine::Model> backpack,
        std::shared_ptr<const MyEngine::Model> cube,
        std::shared_ptr<const MyEngine::Model> sphere,
        const std::shared_ptr<const MyEngine::Texture2D>& backpackNormal);
}
