// 文件职责：使用 stb_image 读取图片并上传 OpenGL 二维纹理，同时支持固定颜色纹理。
// 实现纹理采样参数、纹理单元绑定、加载失败报告和 GPU 纹理释放。

#include <MyEngine/Renderer/Texture2D.h>

#include <glad/gl.h>
#include <stb_image.h>

#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>

namespace MyEngine {

    Texture2D::Texture2D(const std::filesystem::path& path)
        : m_SourcePath(path.lexically_normal())
    {
        int originalChannels = 0;

        // 自动释放 stb_image 分配的 CPU 像素。
        // 即使后面抛出异常，也会执行 stbi_image_free。
        using ImagePixels =
            std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>;

        const auto source = m_SourcePath.u8string();
        const std::string filename(source.begin(), source.end());
        std::FILE* file = nullptr;
#ifdef _WIN32
        _wfopen_s(&file, m_SourcePath.c_str(), L"rb");
#else
        file = std::fopen(m_SourcePath.c_str(), "rb");
#endif
        const std::unique_ptr<std::FILE, decltype(&std::fclose)> input(file, &std::fclose);
        if (!input)
            throw std::runtime_error("Cannot open texture: " + filename);

        ImagePixels pixels(
            stbi_load_from_file(
                input.get(),
                &m_Width,
                &m_Height,
                &originalChannels,
                STBI_rgb_alpha),
            &stbi_image_free);

        if (!pixels)
        {
            const char* reason = stbi_failure_reason();

            throw std::runtime_error(
                "Cannot load texture: " + filename + "\n" +
                (reason != nullptr ? reason : "Unknown error"));
        }

        try
        {
            Upload(pixels.get());
        }
        catch (const std::runtime_error& error)
        {
            throw std::runtime_error("Cannot upload texture " + filename + ": " + error.what());
        }
    }

    Texture2D::Texture2D(const std::array<unsigned char, 4>& rgba)
        : m_Width(1), m_Height(1)
    {
        Upload(rgba.data());
    }

    void Texture2D::Upload(const unsigned char* pixels)
    {
        // 检查图片尺寸是否符合当前显卡的限制。
        GLint maxSize = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);

        if (m_Width <= 0 || m_Height <= 0 ||
            m_Width > maxSize || m_Height > maxSize)
        {
            throw std::runtime_error("Unsupported texture size");
        }

        glGenTextures(1, &m_Texture);

        if (m_Texture == 0)
            throw std::runtime_error("Cannot create texture object");

        // 保存当前纹理单元上的绑定和像素对齐设置。
        // 上传结束后恢复，避免影响其他模块。
        GLint previousTexture = 0;
        GLint previousAlignment = 0;

        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousAlignment);

        glBindTexture(GL_TEXTURE_2D, m_Texture);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

        // GPU 内部使用 RGBA8；CPU 输入也是 RGBA、每通道一个字节。
        glTexImage2D(
            GL_TEXTURE_2D,
            0,
            GL_RGBA8,
            m_Width,
            m_Height,
            0,
            GL_RGBA,
            GL_UNSIGNED_BYTE,
            pixels);

        // 检查基础层是否成功建立。
        GLint uploadedWidth = 0;
        glGetTexLevelParameteriv(
            GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &uploadedWidth);

        if (uploadedWidth != m_Width)
        {
            glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);
            glBindTexture(
                GL_TEXTURE_2D,
                static_cast<GLuint>(previousTexture));

            glDeleteTextures(1, &m_Texture);
            m_Texture = 0;

            throw std::runtime_error("Texture upload failed");
        }

        // 生成缩小显示时使用的多级纹理。
        glGenerateMipmap(GL_TEXTURE_2D);

        glTexParameteri(
            GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);

        glTexParameteri(
            GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

        glTexParameteri(
            GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);

        glTexParameteri(
            GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

        glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);
        glBindTexture(
            GL_TEXTURE_2D,
            static_cast<GLuint>(previousTexture));

    }



    void Texture2D::Bind(unsigned int slot) const
    {
        GLint maxSlots = 0;
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &maxSlots);

        if (slot >= static_cast<unsigned int>(maxSlots))
            throw std::out_of_range("Texture slot is out of range");

        glActiveTexture(GL_TEXTURE0 + slot);
        glBindTexture(GL_TEXTURE_2D, m_Texture);
    }

    Texture2D::~Texture2D()
    {
        if (m_Texture != 0)
            glDeleteTextures(1, &m_Texture);
    }

} // namespace MyEngine

