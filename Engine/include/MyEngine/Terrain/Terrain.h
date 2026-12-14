// 文件职责：定义高度图地形设置、不可变高度采样和生成网格的数据结构。
// 为地形渲染与物理高度场提供共同采样来源，并声明高度读取和网格生成入口。

#pragma once

#include <MyEngine/Renderer/Mesh.h>

#include <filesystem>
#include <memory>

namespace MyEngine {

    class Model;

    struct TerrainSettings
    {
        // 空路径使用内置缓坡，文件高度图的首行映射到 Z = 0。
        std::filesystem::path Heightmap;
        float CellSize = 0.25F;
        float HeightScale = 2.5F;
        float MetersPerTile = 4.0F;
        bool EnableCollision = true;

        [[nodiscard]] bool IsValid() const;
    };

    struct TerrainMeshData
    {
        std::vector<Vertex> Vertices;
        std::vector<std::uint32_t> Indices;
    };

    struct TerrainHeightSamples
    {
        int Width;
        int Depth;
        std::vector<float> Values;
    };

    struct TerrainAsset
    {
        std::shared_ptr<const Model> RenderModel;
        std::shared_ptr<const TerrainHeightSamples> Heights;
    };

    // 高度是线性采样值。CPU 网格生成可单独测试，无需 OpenGL 上下文。
    [[nodiscard]] TerrainMeshData BuildTerrainMesh(const TerrainSettings& settings);
    [[nodiscard]] TerrainAsset BuildTerrainAsset(const TerrainSettings& settings);

} // namespace MyEngine
