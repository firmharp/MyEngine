// 文件职责：声明可共享的模型资源，保存子网格、材质、包围盒及可选的骨架和片段。
// 既支持从文件导入，也支持用已生成的顶点、索引和材质构造模型，供地形等系统复用。

#pragma once

#include <MyEngine/Animation/Animator.h>
#include <MyEngine/Renderer/Mesh.h>
#include <MyEngine/Renderer/Material.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace MyEngine {

    class Model final
    {
    public:
        explicit Model(const std::filesystem::path& path);
        [[nodiscard]] static std::shared_ptr<const Model> FromMesh(
            const std::vector<Vertex>& vertices, const std::vector<std::uint32_t>& indices, Material material);
        [[nodiscard]] const std::filesystem::path& SourcePath() const { return m_SourcePath; }
        // 模型本地坐标下的网格包围盒，可用来初始化碰撞体。
        [[nodiscard]] const glm::vec3& BoundsMin() const { return m_BoundsMin; }
        [[nodiscard]] const glm::vec3& BoundsMax() const { return m_BoundsMax; }

        struct Part
        {
            std::unique_ptr<Mesh> Geometry;
            std::size_t MaterialSlot = 0;
            std::size_t Node = NoAnimationNode;
            ModelBounds LocalBounds{};
            std::vector<SkinJoint> Joints{};
        };

        [[nodiscard]] const std::vector<Part>& Parts() const { return m_Parts; }
        [[nodiscard]] const std::vector<Material>& Materials() const { return m_Materials; }
        [[nodiscard]] const std::vector<AnimationNode>& Nodes() const { return m_Nodes; }
        [[nodiscard]] const std::vector<AnimationClip>& Clips() const { return m_Clips; }
        [[nodiscard]] const std::optional<AnimationPose>& DefaultPose() const { return m_DefaultPose; }

    private:
        Model() = default;

        std::filesystem::path m_SourcePath;
        glm::vec3 m_BoundsMin{0.0F};
        glm::vec3 m_BoundsMax{0.0F};
        std::vector<Material> m_Materials;
        std::vector<Part> m_Parts;
        std::vector<AnimationNode> m_Nodes;
        std::vector<AnimationClip> m_Clips;
        std::optional<AnimationPose> m_DefaultPose;
    };

} // namespace MyEngine
