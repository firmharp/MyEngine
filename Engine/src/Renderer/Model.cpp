// 文件职责：使用 Assimp 导入静态或骨骼模型，包括材质、节点、蒙皮权重和动画关键帧。
// 同时实现从生成网格构造模型的入口，使地形等程序生成几何复用现有模型渲染流程。

#include <MyEngine/Renderer/Model.h>

#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace MyEngine {
namespace {

    glm::mat4 ToMatrix(const aiMatrix4x4& m)
    {
        // GLM 构造参数按列排列，Assimp 的 a/b/c/d 分别是矩阵的行。
        return glm::mat4(m.a1, m.b1, m.c1, m.d1, m.a2, m.b2, m.c2, m.d2,
            m.a3, m.b3, m.c3, m.d3, m.a4, m.b4, m.c4, m.d4);
    }

    glm::vec3 ToVector(const aiVector3D& value) { return {value.x, value.y, value.z}; }

    glm::quat ToRotation(const aiQuaternion& value)
    {
        return glm::normalize(glm::quat(value.w, value.x, value.y, value.z));
    }

    template<typename Key, typename T, typename Convert>
    std::vector<AnimationKey<T>> ReadKeys(const Key* keys, unsigned int count,
        double ticksPerSecond, T fallback, Convert convert)
    {
        if (!count) return {{0.0, fallback}};
        std::vector<AnimationKey<T>> result;
        result.reserve(count);
        for (unsigned int i = 0; i < count; ++i)
            result.push_back({keys[i].mTime / ticksPerSecond, convert(keys[i].mValue)});
        return result;
    }

    void ReadSkinWeights(const aiMesh& mesh, std::vector<Vertex>& vertices)
    {
        using Influence = std::pair<std::uint32_t, float>;
        std::vector<std::vector<Influence>> influences(vertices.size());
        for (unsigned int joint = 0; joint < mesh.mNumBones; ++joint)
        {
            const auto& bone = *mesh.mBones[joint];
            for (unsigned int i = 0; i < bone.mNumWeights; ++i)
            {
                const auto& value = bone.mWeights[i];
                if (value.mVertexId >= vertices.size() || !std::isfinite(value.mWeight) || value.mWeight < 0.0F)
                    throw std::runtime_error("Invalid mesh skin weight");
                if (value.mWeight > 0.0F)
                    influences[value.mVertexId].emplace_back(joint, value.mWeight);
            }
        }
        for (std::size_t i = 0; i < vertices.size(); ++i)
        {
            auto& weights = influences[i];
            auto& vertex = vertices[i];
            const auto count = std::min(weights.size(), vertex.JointIndices.size());
            std::stable_sort(weights.begin(), weights.end(),
                [](const auto& a, const auto& b) { return a.second > b.second; });
            double total = 0.0;
            for (std::size_t j = 0; j < count; ++j) total += weights[j].second;
            for (std::size_t j = 0; j < count; ++j)
            {
                vertex.JointIndices[j] = weights[j].first;
                vertex.JointWeights[j] = static_cast<float>(weights[j].second / total);
            }
        }
    }

} // namespace

    std::shared_ptr<const Model> Model::FromMesh(
        const std::vector<Vertex>& vertices, const std::vector<std::uint32_t>& indices, Material material)
    {
        if (indices.empty() || indices.size() % 3 != 0)
            throw std::invalid_argument("A generated model needs triangle indices");

        auto model = std::shared_ptr<Model>(new Model());
        bool first = true;
        for (const auto index : indices)
        {
            if (index >= vertices.size())
                throw std::invalid_argument("Generated model index out of bounds");
            const auto& position = vertices[index].Position;
            if (first)
            {
                model->m_BoundsMin = model->m_BoundsMax = position;
                first = false;
            }
            else
            {
                model->m_BoundsMin = glm::min(model->m_BoundsMin, position);
                model->m_BoundsMax = glm::max(model->m_BoundsMax, position);
            }
        }
        model->m_Materials.push_back(std::move(material));
        model->m_Parts.push_back({std::make_unique<Mesh>(vertices, indices), 0});
        return model;
    }

    Model::Model(const std::filesystem::path& path)
        : m_SourcePath(path.lexically_normal())
    {
        // Importer 持有 aiScene，构造期间将数据复制到引擎资源。
        // 静态模型将节点变换烘焙进顶点，并在导入时调整 V 坐标。
        Assimp::Importer importer;
        const aiScene* scene = importer.ReadFile(path.string(), 0);
        bool preserveNodes = false;
        if (scene)
        {
            preserveNodes = scene->HasAnimations();
            for (unsigned int i = 0; i < scene->mNumMeshes; ++i)
                preserveNodes |= scene->mMeshes[i]->HasBones();
            const unsigned int flags = aiProcess_Triangulate | aiProcess_GenSmoothNormals |
                aiProcess_FlipUVs | aiProcess_CalcTangentSpace;
            scene = importer.ApplyPostProcessing(flags | (preserveNodes ? 0U : aiProcess_PreTransformVertices));
        }

        if (!scene || !scene->mRootNode ||
            (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) != 0)
        {
            throw std::runtime_error(
                "Failed to import " + path.string() + ": " +
                importer.GetErrorString());
        }

        std::vector<std::pair<unsigned int, std::size_t>> instances;
        std::unordered_map<std::string, std::size_t> nodeIndices;
        if (preserveNodes)
        {
            const auto addNode = [&](auto& visit, const aiNode& node, std::size_t parent) -> void {
                const auto index = m_Nodes.size();
                aiVector3D scale, position;
                aiQuaternion rotation;
                node.mTransformation.Decompose(scale, rotation, position);
                m_Nodes.push_back({parent, ToMatrix(node.mTransformation),
                    {ToVector(position), ToRotation(rotation), ToVector(scale)}});
                auto [found, inserted] = nodeIndices.try_emplace(node.mName.C_Str(), index);
                if (!inserted) found->second = NoAnimationNode;
                for (unsigned int i = 0; i < node.mNumMeshes; ++i)
                    instances.emplace_back(node.mMeshes[i], index);
                for (unsigned int i = 0; i < node.mNumChildren; ++i)
                    visit(visit, *node.mChildren[i], index);
            };
            addNode(addNode, *scene->mRootNode, NoAnimationNode);
        }
        else
        {
            for (unsigned int i = 0; i < scene->mNumMeshes; ++i)
                instances.emplace_back(i, NoAnimationNode);
        }
        const auto findNode = [&](const aiString& name) {
            const auto found = nodeIndices.find(name.C_Str());
            if (found == nodeIndices.end() || found->second == NoAnimationNode)
                throw std::runtime_error("Missing or ambiguous animation node '" + std::string(name.C_Str()) +
                    "' in " + path.string());
            return found->second;
        };

        for (unsigned int i = 0; i < scene->mNumAnimations; ++i)
        {
            const auto& source = *scene->mAnimations[i];
            if (!source.mNumChannels) continue;
            // 未指定刻度频率时使用本引擎的 25 ticks/s 约定。
            const double rate = source.mTicksPerSecond > 0.0 ? source.mTicksPerSecond : 25.0;
            AnimationClip clip{source.mName.C_Str(), source.mDuration / rate, {}};
            for (unsigned int j = 0; j < source.mNumChannels; ++j)
            {
                const auto& channel = *source.mChannels[j];
                const auto nodeIndex = findNode(channel.mNodeName);
                const auto& defaults = m_Nodes[nodeIndex].DefaultTRS;
                clip.Tracks.push_back({nodeIndex,
                    ReadKeys(channel.mPositionKeys, channel.mNumPositionKeys, rate, defaults.Translation, ToVector),
                    ReadKeys(channel.mRotationKeys, channel.mNumRotationKeys, rate, defaults.Rotation, ToRotation),
                    ReadKeys(channel.mScalingKeys, channel.mNumScalingKeys, rate, defaults.Scale, ToVector)});
            }
            m_Clips.push_back(std::move(clip));
        }

        std::unordered_map<std::filesystem::path, std::shared_ptr<const Texture2D>> textures;
        std::unordered_map<unsigned int, std::size_t> materialSlots;
        const auto loadTexture = [&](const aiMaterial& material, aiTextureType type)
            -> std::shared_ptr<const Texture2D>
            {
                aiString name;
                if (material.GetTextureCount(type) == 0)
                    return nullptr; // 没声明这张图，渲染时使用默认纹理。
                if (material.GetTexture(type, 0, &name) != AI_SUCCESS || name.length == 0)
                    throw std::runtime_error("Invalid texture reference in " + path.string());
                if (name.C_Str()[0] == '*')
                    throw std::runtime_error("Embedded textures are not supported in " + path.string());

                // 材质里的贴图路径相对模型目录，同一路径只解码并上传一次。
                const auto texturePath =
                    (path.parent_path() / std::filesystem::path(std::u8string(
                        name.C_Str(), name.C_Str() + name.length))).lexically_normal();

                auto texture = textures.find(texturePath);
                if (texture == textures.end())
                {
                    texture = textures.emplace(
                        texturePath, std::make_shared<Texture2D>(texturePath)).first;
                }

                return texture->second;
            };

        for (const auto& [meshIndex, nodeIndex] : instances)
        {
            const aiMesh& source = *scene->mMeshes[meshIndex];
            const bool hasTangentSpace = source.HasNormals() && source.HasTextureCoords(0) &&
                source.HasTangentsAndBitangents();

            std::vector<Vertex> vertices;
            vertices.reserve(source.mNumVertices);

            for (unsigned int j = 0; j < source.mNumVertices; ++j)
            {
                Vertex vertex;
                const auto& position = source.mVertices[j];
                vertex.Position = { position.x, position.y, position.z };

                if (source.HasNormals())
                {
                    const auto& normal = source.mNormals[j];
                    vertex.Normal = { normal.x, normal.y, normal.z };
                }

                if (source.HasTextureCoords(0))
                {
                    const auto& uv = source.mTextureCoords[0][j];
                    vertex.TexCoord = { uv.x, uv.y };
                }

                if (hasTangentSpace)
                {
                    const auto& t = source.mTangents[j];
                    const auto& b = source.mBitangents[j];
                    const glm::vec3 tangent(t.x, t.y, t.z);
                    const glm::vec3 bitangent(b.x, b.y, b.z);
                    const float lengthSquared = glm::dot(tangent, tangent);
                    const float orientation = glm::dot(glm::cross(vertex.Normal, tangent), bitangent);
                    if (std::isfinite(lengthSquared) && lengthSquared > 1e-10F &&
                        std::isfinite(orientation) && std::abs(orientation) > 1e-6F)
                    {
                        // UV 的 V 翻转用于匹配图片行序。法线图的 +Y 仍沿素材的原始 +V。
                        vertex.Tangent = glm::vec4(tangent / std::sqrt(lengthSquared),
                            orientation < 0.0F ? 1.0F : -1.0F);
                    }
                }
                vertices.push_back(vertex);
            }

            std::vector<std::uint32_t> indices;
            for (unsigned int j = 0; j < source.mNumFaces; ++j)
            {
                const aiFace& face = source.mFaces[j];
                if (face.mNumIndices != 3)
                    continue;

                indices.insert(indices.end(), face.mIndices, face.mIndices + 3);
            }

            if (indices.empty())
                continue;

            ModelBounds bounds{vertices[indices.front()].Position, vertices[indices.front()].Position};
            for (const auto index : indices)
            {
                const auto& position = vertices[index].Position;
                bounds.Min = glm::min(bounds.Min, position);
                bounds.Max = glm::max(bounds.Max, position);
            }
            if (m_Parts.empty())
            {
                m_BoundsMin = bounds.Min;
                m_BoundsMax = bounds.Max;
            }
            m_BoundsMin = glm::min(m_BoundsMin, bounds.Min);
            m_BoundsMax = glm::max(m_BoundsMax, bounds.Max);

            if (source.mNumBones > MaxSkinJoints)
                throw std::runtime_error("Submesh exceeds the 48-joint skinning limit: " + path.string());
            std::vector<SkinJoint> joints;
            joints.reserve(source.mNumBones);
            for (unsigned int i = 0; i < source.mNumBones; ++i)
            {
                const auto& bone = *source.mBones[i];
                joints.push_back({findNode(bone.mName), ToMatrix(bone.mOffsetMatrix)});
            }
            if (!joints.empty()) ReadSkinWeights(source, vertices);

            const auto [slot, inserted] = materialSlots.try_emplace(source.mMaterialIndex, m_Materials.size());
            if (inserted)
            {
                const aiMaterial& sourceMaterial = *scene->mMaterials[source.mMaterialIndex];
                Material material;
                material.DiffuseMap = loadTexture(sourceMaterial, aiTextureType_DIFFUSE);
                material.SpecularMap = loadTexture(sourceMaterial, aiTextureType_SPECULAR);
                m_Materials.push_back(std::move(material));
            }
            m_Parts.push_back({
                std::make_unique<Mesh>(vertices, indices), slot->second, nodeIndex, bounds, std::move(joints)
                });
        }

        if (m_Parts.empty())
            throw std::runtime_error("No triangle meshes in " + path.string());
        if (preserveNodes)
        {
            m_DefaultPose = EvaluatePose(*this);
            m_BoundsMin = m_DefaultPose->Bounds.Min;
            m_BoundsMax = m_DefaultPose->Bounds.Max;
        }
    }

} // namespace MyEngine
