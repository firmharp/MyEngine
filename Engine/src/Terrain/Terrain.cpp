// 文件职责：读取高度图或生成内置示例高度，按网格采样建立顶点、法线、UV 和三角形索引。
// 输出渲染网格及共享 CPU 高度数据，使地形显示与物理高度场使用相同地形来源。

#include <MyEngine/Terrain/Terrain.h>
#include <MyEngine/Renderer/Model.h>

#include <stb_image.h>

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

namespace MyEngine {
namespace {

    TerrainHeightSamples LoadHeights(const std::filesystem::path& path)
    {
        if (path.empty())
        {
            constexpr int size = 128;
            TerrainHeightSamples demo{size, size, std::vector<float>(size * size)};
            for (int z = 0; z < size; ++z)
            {
                for (int x = 0; x < size; ++x)
                {
                    const float u = static_cast<float>(x) / (size - 1);
                    const float v = static_cast<float>(z) / (size - 1);
                    const float dx = u - 0.35F;
                    const float dz = v - 0.32F;
                    demo.Values[z * size + x] = 0.22F + 0.16F * std::sin(u * 9.0F) * std::cos(v * 8.0F)
                        + 0.55F * std::exp(-20.0F * (dx * dx + dz * dz));
                }
            }
            return demo;
        }

        std::FILE* file = nullptr;
#ifdef _WIN32
        _wfopen_s(&file, path.c_str(), L"rb");
#else
        file = std::fopen(path.c_str(), "rb");
#endif
        const std::unique_ptr<std::FILE, decltype(&std::fclose)> input(file, &std::fclose);
        const auto utf8 = path.generic_u8string();
        const std::string filename(utf8.begin(), utf8.end());
        if (!input)
            throw std::runtime_error("Cannot open heightmap: " + filename);

        int width = 0, depth = 0, channels = 0;
        if (!stbi_info_from_file(input.get(), &width, &depth, &channels))
            throw std::runtime_error("Cannot read heightmap: " + filename);
        if (width < 2 || depth < 2 || width > 1024 || depth > 1024)
            throw std::runtime_error("Heightmap dimensions must be between 2 and 1024: " + filename);

        const std::unique_ptr<stbi_us, decltype(&stbi_image_free)> pixels(
            stbi_load_from_file_16(input.get(), &width, &depth, &channels, STBI_grey), &stbi_image_free);
        if (!pixels || width < 2 || depth < 2 || width > 1024 || depth > 1024)
            throw std::runtime_error("Cannot decode heightmap: " + filename);

        TerrainHeightSamples samples{width, depth, std::vector<float>(static_cast<std::size_t>(width) * depth)};
        for (std::size_t i = 0; i < samples.Values.size(); ++i)
            samples.Values[i] = static_cast<float>(pixels.get()[i]) / 65535.0F;
        return samples;
    }

    TerrainHeightSamples LoadTerrainSamples(const TerrainSettings& settings)
    {
        if (!settings.IsValid())
            throw std::invalid_argument("Invalid terrain dimensions or texture scale");

        return LoadHeights(settings.Heightmap);
    }

    TerrainMeshData BuildMesh(const TerrainSettings& settings, const TerrainHeightSamples& samples)
    {
        const auto width = static_cast<std::uint32_t>(samples.Width);
        const auto depth = static_cast<std::uint32_t>(samples.Depth);
        TerrainMeshData mesh;
        mesh.Vertices.resize(samples.Values.size());
        mesh.Indices.reserve(static_cast<std::size_t>(width - 1) * (depth - 1) * 6);

        for (std::uint32_t z = 0; z < depth; ++z)
        {
            for (std::uint32_t x = 0; x < width; ++x)
            {
                const auto i = z * width + x;
                auto& vertex = mesh.Vertices[i];
                vertex.Position = {static_cast<float>(x) * settings.CellSize,
                    samples.Values[i] * settings.HeightScale, static_cast<float>(z) * settings.CellSize};
                vertex.Normal = glm::vec3(0.0F);
                vertex.TexCoord = glm::vec2(vertex.Position.x, vertex.Position.z) / settings.MetersPerTile;
            }
        }

        for (std::uint32_t z = 0; z + 1 < depth; ++z)
        {
            for (std::uint32_t x = 0; x + 1 < width; ++x)
            {
                const auto a = z * width + x;
                const auto b = a + 1;
                const auto c = a + width;
                const auto d = c + 1;
                // 沿 A-D 切开，平地的三角形绕序朝 +Y。
                mesh.Indices.insert(mesh.Indices.end(), {a, c, d, a, d, b});
            }
        }

        for (std::size_t i = 0; i < mesh.Indices.size(); i += 3)
        {
            auto& a = mesh.Vertices[mesh.Indices[i]];
            auto& b = mesh.Vertices[mesh.Indices[i + 1]];
            auto& c = mesh.Vertices[mesh.Indices[i + 2]];
            const auto normal = glm::cross(b.Position - a.Position, c.Position - a.Position);
            a.Normal += normal;
            b.Normal += normal;
            c.Normal += normal;
        }
        for (auto& vertex : mesh.Vertices)
            vertex.Normal = glm::normalize(vertex.Normal);

        return mesh;
    }

} // namespace

    bool TerrainSettings::IsValid() const
    {
        return CellSize >= 0.01F && CellSize <= 100.0F &&
            HeightScale >= 0.0F && HeightScale <= 1000.0F &&
            MetersPerTile >= 0.01F && MetersPerTile <= 1000.0F;
    }

    TerrainMeshData BuildTerrainMesh(const TerrainSettings& settings)
    {
        return BuildMesh(settings, LoadTerrainSamples(settings));
    }

    TerrainAsset BuildTerrainAsset(const TerrainSettings& settings)
    {
        auto heights = std::make_shared<const TerrainHeightSamples>(LoadTerrainSamples(settings));
        const auto mesh = BuildMesh(settings, *heights);
        Material material;
        material.DiffuseMap = std::make_shared<Texture2D>(std::array<unsigned char, 4>{95, 142, 68, 255});
        return {Model::FromMesh(mesh.Vertices, mesh.Indices, std::move(material)), std::move(heights)};
    }

} // namespace MyEngine
