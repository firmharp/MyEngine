// 文件职责：定义顶点格式和独占 GPU 网格资源的 Mesh 接口。
// 网格只保存几何并提交索引绘制，着色器、材质和变换由外部渲染器设置。

#pragma once

#include <array>
#include <cstdint>
#include <vector>
#include <glm/glm.hpp>

namespace MyEngine {

    // 一个顶点的完整数据，布局与模型顶点着色器对应。
    struct Vertex
    {
        glm::vec3 Position{ 0.0F };
        glm::vec3 Normal{ 0.0F, 0.0F, 1.0F };
        glm::vec2 TexCoord{ 0.0F };
        // xyz 为切线，w 的符号用于恢复副切线。0 表示无有效切线。
        glm::vec4 Tangent{ 0.0F };
        std::array<std::uint32_t, 4> JointIndices{};
        std::array<float, 4> JointWeights{};
    };

    // 独占 VAO、VBO、EBO。
    // 构造、绘制、销毁必须在有效的 OpenGL 上下文中执行。
    class Mesh final
    {
    public:
        Mesh(
            const std::vector<Vertex>& vertices,
            const std::vector<std::uint32_t>& indices);

        ~Mesh();

        Mesh(const Mesh&) = delete;
        Mesh& operator=(const Mesh&) = delete;

        // 调用前，由外部绑定 Shader、设置矩阵与材质。
        void Draw() const;

        [[nodiscard]] std::uint32_t IndexCount() const
        {
            return m_IndexCount;
        }

    private:
        void Release();

        unsigned int m_VertexArray = 0;
        unsigned int m_VertexBuffer = 0;
        unsigned int m_IndexBuffer = 0;

        std::uint32_t m_IndexCount = 0;
    };

} // namespace MyEngine
