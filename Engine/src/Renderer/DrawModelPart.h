// 文件职责：为模型、阴影、拾取和 SSAO 通道统一绑定子网格姿势。
#pragma once

#include <MyEngine/Renderer/RenderSnapshot.h>
#include <MyEngine/Renderer/Shader.h>

namespace MyEngine {

    inline void BindModelPartPose(const Shader& shader, const RenderItem& item, std::size_t partIndex)
    {
        const auto* pose = item.Pose ? &item.Pose->Parts[partIndex] : nullptr;
        const bool skinned = pose && !pose->JointMatrices.empty();
        shader.SetInt("useSkinning", skinned ? 1 : 0);
        shader.SetMat4("meshToAsset", pose ? pose->MeshToAsset : glm::mat4(1.0F));
        if (skinned) shader.SetMat4Array("boneMatrices[0]", pose->JointMatrices);
    }

} // namespace MyEngine
