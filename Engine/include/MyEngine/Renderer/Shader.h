// 文件职责：声明 OpenGL 着色器程序的资源封装及 uniform、uniform block 参数绑定接口。
// 负责程序所有权；顶点和片元 GLSL 文件由实现层在运行时读取、编译和链接。

#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <glm/glm.hpp>

namespace MyEngine {

    // 一个对象独占一个 OpenGL Shader Program。
    // 创建、使用、销毁时必须有有效的 OpenGL 上下文。
    class Shader final
    {
    public:
        Shader(
            const std::filesystem::path& vertexPath,
            const std::filesystem::path& fragmentPath);

        ~Shader();

        // 禁止复制 GPU 编号，避免多个对象重复删除同一个 Program。
        Shader(const Shader&) = delete;
        Shader& operator=(const Shader&) = delete;

        void Bind() const;
        static void Unbind();

        // 设置 Uniform 前，必须先 Bind 当前 Shader。
        void BindUniformBlock(const std::string& name, unsigned int binding) const;
        void SetInt(const std::string& name, int value) const;
        void SetFloat(const std::string& name, float value) const;
        void SetVec3(const std::string& name, const glm::vec3& value) const;
        void SetMat4(const std::string& name, const glm::mat4& value) const;
        void SetMat4Array(const std::string& first, std::span<const glm::mat4> values) const;

    private:
        int GetUniformLocation(const std::string& name) const;

        unsigned int m_Program = 0;
    };

} // namespace MyEngine
