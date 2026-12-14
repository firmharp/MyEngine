// 文件职责：定义方向光四级 CSM 的分界、矩阵、深度范围、纹素尺度和偏移计算结果。
// 声明根据相机快照与场景包围盒构建稳定级联阴影范围的 CPU 计算入口。

#pragma once
#include <MyEngine/Renderer/RenderSnapshot.h>

namespace MyEngine {
    struct ShadowCascade
    {
        glm::mat4 Matrix{1};
        float Near = 0.1F, Far = 1, Extent = 1, WorldTexel = 1;
        float MinBias = 0, SlopeBias = 0;
    };
    struct DirectionalCascades
    {
        std::array<ShadowCascade, 4> Cascades;
        std::array<float, 4> Splits{};
        float CameraNear = 0, ShadowFar = 0;
        int Count = 0;
    };
    // 从投影矩阵恢复裁剪距离，兼容现有透视/正交相机，避免重复元数据不同步。
    DirectionalCascades BuildDirectionalCascades(const RenderSnapshot& snapshot,
        const DirectionalLightData& light, int resolution = 2048);
}
