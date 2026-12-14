// 文件职责：读取 GLSL 文件并完成 OpenGL 着色器编译、程序链接与错误报告。
// 实现程序绑定、uniform 参数上传、uniform block 绑定和程序资源释放。

#include <MyEngine/Renderer/Shader.h>

#include <glad/gl.h>
#include <glm/gtc/type_ptr.hpp>

#include <fstream>
#include <sstream>
#include <stdexcept>

namespace MyEngine {
    namespace {

        // 读取整个文件。失败时停止初始化，而不是继续编译空源码。
        std::string ReadTextFile(const std::filesystem::path& path)
        {
            std::ifstream file(path, std::ios::binary);

            if (!file.is_open())
            {
                throw std::runtime_error(
                    "Cannot open shader file: " + path.string());
            }

            std::ostringstream buffer;
            buffer << file.rdbuf();

            if (file.bad())
            {
                throw std::runtime_error(
                    "Cannot read shader file: " + path.string());
            }

            return buffer.str();
        }

        std::string ReadShaderSource(const std::filesystem::path& path)
        {
            auto source = ReadTextFile(path);
            // GLSL 3.30 的编译器接收展开后的源码。共用文件位于着色器同目录。
            for (const char* file : {"skinning.glsl", "atmosphere.glsl"})
            {
                const std::string directive = std::string("#include \"") + file + "\"";
                if (const auto offset = source.find(directive); offset != std::string::npos)
                    source.replace(offset, directive.size(), ReadTextFile(path.parent_path() / file));
            }
            return source;
        }

        // 编译单个阶段：顶点着色器或片段着色器。
        GLuint CompileShader(
            GLenum type,
            const std::string& source,
            const std::filesystem::path& path)
        {
            const GLuint shader = glCreateShader(type);

            if (shader == 0)
                throw std::runtime_error("Cannot create shader object");

            const char* sourcePointer = source.c_str();

            glShaderSource(shader, 1, &sourcePointer, nullptr);
            glCompileShader(shader);

            GLint success = GL_FALSE;
            glGetShaderiv(shader, GL_COMPILE_STATUS, &success);

            if (success != GL_TRUE)
            {
                char message[1024] = {};
                glGetShaderInfoLog(
                    shader, sizeof(message), nullptr, message);

                glDeleteShader(shader);

                throw std::runtime_error(
                    "Shader compilation failed: " +
                    path.string() + "\n" + message);
            }

            return shader;
        }

    } // namespace






    Shader::Shader(
        const std::filesystem::path& vertexPath,
        const std::filesystem::path& fragmentPath)
    {
        const std::string vertexSource = ReadShaderSource(vertexPath);
        const std::string fragmentSource = ReadShaderSource(fragmentPath);

        GLuint vertexShader = 0;
        GLuint fragmentShader = 0;

        try
        {
            vertexShader = CompileShader(
                GL_VERTEX_SHADER, vertexSource, vertexPath);

            fragmentShader = CompileShader(
                GL_FRAGMENT_SHADER, fragmentSource, fragmentPath);

            m_Program = glCreateProgram();

            if (m_Program == 0)
                throw std::runtime_error("Cannot create shader program");

            glAttachShader(m_Program, vertexShader);
            glAttachShader(m_Program, fragmentShader);
            glLinkProgram(m_Program);

            GLint success = GL_FALSE;
            glGetProgramiv(m_Program, GL_LINK_STATUS, &success);

            if (success != GL_TRUE)
            {
                char message[1024] = {};
                glGetProgramInfoLog(
                    m_Program, sizeof(message), nullptr, message);

                throw std::runtime_error(
                    std::string("Shader program linking failed: ") +
                    message);
            }
        }
        catch (...)
        {
            // 构造失败时 Shader 析构函数不会执行，
            // 因此在这里清理已经创建的 GPU 对象。
            if (m_Program != 0)
            {
                glDeleteProgram(m_Program);
                m_Program = 0;
            }

            if (vertexShader != 0)
                glDeleteShader(vertexShader);

            if (fragmentShader != 0)
                glDeleteShader(fragmentShader);

            throw;
        }

        // 链接成功后，Program 已包含执行所需内容。
        // 分离并删除不再需要的单独 Shader 对象。
        glDetachShader(m_Program, vertexShader);
        glDetachShader(m_Program, fragmentShader);

        glDeleteShader(vertexShader);
        glDeleteShader(fragmentShader);
    }



    Shader::~Shader()
    {
        if (m_Program != 0)
            glDeleteProgram(m_Program);
    }

    void Shader::Bind() const
    {
        glUseProgram(m_Program);
    }

    void Shader::Unbind()
    {
        glUseProgram(0);
    }

    int Shader::GetUniformLocation(const std::string& name) const
    {
        return glGetUniformLocation(m_Program, name.c_str());
    }

    void Shader::BindUniformBlock(const std::string& name, unsigned int binding) const
    {
        const auto index = glGetUniformBlockIndex(m_Program, name.c_str());
        if (index == GL_INVALID_INDEX) throw std::runtime_error("Missing uniform block: " + name);
        glUniformBlockBinding(m_Program, index, binding);
    }

    void Shader::SetInt(
        const std::string& name, int value) const
    {
        glUniform1i(GetUniformLocation(name), value);
    }

    void Shader::SetFloat(
        const std::string& name, float value) const
    {
        glUniform1f(GetUniformLocation(name), value);
    }

    void Shader::SetVec3(
        const std::string& name,
        const glm::vec3& value) const
    {
        glUniform3fv(
            GetUniformLocation(name),
            1,
            glm::value_ptr(value));
    }

    void Shader::SetMat4(
        const std::string& name,
        const glm::mat4& value) const
    {
        glUniformMatrix4fv(
            GetUniformLocation(name),
            1,
            GL_FALSE,
            glm::value_ptr(value));
    }

    void Shader::SetMat4Array(const std::string& first, std::span<const glm::mat4> values) const
    {
        static_assert(sizeof(glm::mat4) == sizeof(float) * 16);
        if (!values.empty())
            glUniformMatrix4fv(GetUniformLocation(first), static_cast<GLsizei>(values.size()),
                GL_FALSE, glm::value_ptr(values.front()));
    }

} // namespace MyEngine
