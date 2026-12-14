// 文件职责：声明二维纹理资源，支持从图片文件或固定 RGBA 颜色创建并绑定纹理。
// 保存 GPU 编号及资源来源等信息，供模型材质、资源面板和场景保存复用。

#pragma once

#include <array>
#include <filesystem>

namespace MyEngine {

    // 一个对象独占一个 OpenGL 二维纹理。
    // 创建、使用、销毁时都需要有效的 OpenGL 上下文。
    class Texture2D final
    {
    public:
        explicit Texture2D(const std::filesystem::path& path);
        explicit Texture2D(const std::array<unsigned char, 4>& rgba);
        ~Texture2D();

        Texture2D(const Texture2D&) = delete;
        Texture2D& operator=(const Texture2D&) = delete;

        // 将纹理绑定到指定纹理单元，供 Shader 采样。
        void Bind(unsigned int slot = 0) const;

        [[nodiscard]] int Width() const { return m_Width; }
        [[nodiscard]] int Height() const { return m_Height; }
        [[nodiscard]] const std::filesystem::path& SourcePath() const { return m_SourcePath; }

        // 供 ImGui 等适配代码使用，不表示转移所有权。
        [[nodiscard]] unsigned int RendererID() const
        {
            return m_Texture;
        }

    private:
        void Upload(const unsigned char* pixels);

        std::filesystem::path m_SourcePath;
        unsigned int m_Texture = 0;
        int m_Width = 0;
        int m_Height = 0;
    };

} // namespace MyEngine
