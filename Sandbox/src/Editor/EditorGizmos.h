// 文件职责：声明仅编辑状态显示的光源和相机图标、方向标记及鼠标命中查询接口。
// 标记叠加在视口图像之上，不写入场景 HDR、阴影图或运行时游戏画面。

#pragma once
#include <MyEngine/Scene/Scene.h>
#include <imgui.h>

namespace Sandbox {
    // 编辑器屏幕叠加层，不进入 HDR、阴影或游戏渲染；返回鼠标下的光源或相机 ID。
    MyEngine::EntityID DrawEditorGizmos(const MyEngine::Scene& scene, const glm::mat4& viewProjection,
        ImVec2 imageMin, ImVec2 imageSize, MyEngine::EntityID selected, bool editorVisible);
}
