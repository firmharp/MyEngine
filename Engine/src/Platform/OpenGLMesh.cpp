// 文件职责：将顶点和索引上传到 OpenGL VAO、VBO、EBO，并配置位置、法线和 UV 顶点属性。
// 实现索引绘制与 GPU 几何资源释放，不在网格内部处理材质或场景状态。

#include <MyEngine/Renderer/Mesh.h>

#include <glad/gl.h>

#include <cstddef>
#include <limits>
#include <stdexcept>

namespace MyEngine {

    Mesh::Mesh(
        const std::vector<Vertex>& vertices,
        const std::vector<std::uint32_t>& indices)
    {
        if (vertices.empty() || indices.empty())
            throw std::invalid_argument("Mesh data cannot be empty");

        if (indices.size() % 3 != 0)
            throw std::invalid_argument(
                "Triangle mesh index count must be a multiple of 3");

        // glDrawElements 的数量参数使用 GLsizei。
        if (indices.size() >
            static_cast<std::size_t>(std::numeric_limits<GLsizei>::max()))
        {
            throw std::invalid_argument("Mesh has too many indices");
        }

        // 每个索引都必须指向有效顶点。
        for (const auto index : indices)
        {
            if (index >= vertices.size())
                throw std::invalid_argument("Mesh index is out of range");
        }

        m_IndexCount = static_cast<std::uint32_t>(indices.size());

        glGenVertexArrays(1, &m_VertexArray);
        glGenBuffers(1, &m_VertexBuffer);
        glGenBuffers(1, &m_IndexBuffer);

        if (m_VertexArray == 0 ||
            m_VertexBuffer == 0 ||
            m_IndexBuffer == 0)
        {
            Release();
            throw std::runtime_error("Cannot create mesh GPU objects");
        }

        glBindVertexArray(m_VertexArray);

        // 上传顶点数据。
        glBindBuffer(GL_ARRAY_BUFFER, m_VertexBuffer);

        glBufferData(
            GL_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex)),
            vertices.data(),
            GL_STATIC_DRAW);

        // 上传索引数据；EBO 的绑定关系会被当前 VAO 记录。
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_IndexBuffer);

        glBufferData(
            GL_ELEMENT_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(
                indices.size() * sizeof(std::uint32_t)),
            indices.data(),
            GL_STATIC_DRAW);

        // location 0：位置。
        glEnableVertexAttribArray(0);

        glVertexAttribPointer(
            0,
            3,
            GL_FLOAT,
            GL_FALSE,
            sizeof(Vertex),
            reinterpret_cast<const void*>(offsetof(Vertex, Position)));

        // location 1：法线。
        glEnableVertexAttribArray(1);

        glVertexAttribPointer(
            1,
            3,
            GL_FLOAT,
            GL_FALSE,
            sizeof(Vertex),
            reinterpret_cast<const void*>(offsetof(Vertex, Normal)));

        // location 2：纹理坐标。
        glEnableVertexAttribArray(2);

        glVertexAttribPointer(
            2,
            2,
            GL_FLOAT,
            GL_FALSE,
            sizeof(Vertex),
            reinterpret_cast<const void*>(offsetof(Vertex, TexCoord)));

        // location 3：切线方向及手性。
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex),
            reinterpret_cast<const void*>(offsetof(Vertex, Tangent)));

        // 整数索引直接交给 GLSL uvec4，影响权重仍是浮点属性。
        glEnableVertexAttribArray(4);
        glVertexAttribIPointer(4, 4, GL_UNSIGNED_INT, sizeof(Vertex),
            reinterpret_cast<const void*>(offsetof(Vertex, JointIndices)));
        glEnableVertexAttribArray(5);
        glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex),
            reinterpret_cast<const void*>(offsetof(Vertex, JointWeights)));

        // 先解除 VAO，保留该 VAO 对 EBO 的记录。
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }


    void Mesh::Draw() const
    {
        glBindVertexArray(m_VertexArray);

        glDrawElements(
            GL_TRIANGLES,
            static_cast<GLsizei>(m_IndexCount),
            GL_UNSIGNED_INT,
            nullptr);

        glBindVertexArray(0);
    }

    void Mesh::Release()
    {
        if (m_VertexArray != 0)
        {
            glDeleteVertexArrays(1, &m_VertexArray);
            m_VertexArray = 0;
        }

        if (m_VertexBuffer != 0)
        {
            glDeleteBuffers(1, &m_VertexBuffer);
            m_VertexBuffer = 0;
        }

        if (m_IndexBuffer != 0)
        {
            glDeleteBuffers(1, &m_IndexBuffer);
            m_IndexBuffer = 0;
        }

        m_IndexCount = 0;
    }

    Mesh::~Mesh()
    {
        Release();
    }

} // namespace MyEngine
