// 文件职责：重复同一段森林镜头，对比关闭剔除、线性 AABB 和 BVH，并验证画面与拾取一致。
#include "../src/Editor/ForestScene.h"

#include <MyEngine/Core/Window.h>
#include <MyEngine/Renderer/Framebuffer.h>
#include <MyEngine/Renderer/Model.h>
#include <MyEngine/Renderer/SceneRenderer.h>
#include <MyEngine/Renderer/ToneMapPass.h>
#include <glad/gl.h>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace {
    using namespace MyEngine;
    using Clock = std::chrono::steady_clock;
    using Milliseconds = std::chrono::duration<double, std::milli>;
    constexpr int Width = 960, Height = 540;

    RenderCamera Camera(int frame)
    {
        const float angle = static_cast<float>(frame) / 24.0F * 2.0F * std::numbers::pi_v<float>;
        const auto position = Sandbox::ForestViewPosition + glm::vec3(std::sin(angle) * 3.0F, 0.0F,
            -8.0F * (1.0F - std::cos(angle)));
        const auto forward = glm::vec3(std::sin(angle) * 0.46F, -0.07F, -1.0F);
        return {glm::lookAt(position, position + forward, glm::vec3(0, 1, 0)),
            glm::perspective(glm::radians(45.0F), static_cast<float>(Width) / Height, 0.1F, 195.0F), position};
    }

    template <typename T>
    std::vector<T> ReadColor(const Framebuffer& target, GLenum type)
    {
        std::vector<T> pixels(static_cast<std::size_t>(Width) * Height * 4);
        glBindTexture(GL_TEXTURE_2D, target.ColorTextureID());
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, type, pixels.data());
        return pixels;
    }

    std::vector<int> ReadPicking(const Framebuffer& target)
    {
        std::vector<int> pixels(static_cast<std::size_t>(Width) * Height);
        glBindTexture(GL_TEXTURE_2D, target.PickTextureID());
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RED_INTEGER, GL_INT, pixels.data());
        return pixels;
    }

    void SavePreview(const std::filesystem::path& path, const Framebuffer& target)
    {
        const auto pixels = ReadColor<unsigned char>(target, GL_UNSIGNED_BYTE);
        std::ofstream image(path, std::ios::binary);
        image.exceptions(std::ios::failbit | std::ios::badbit);
        image << "P6\n" << Width << ' ' << Height << "\n255\n";
        for (int y = Height - 1; y >= 0; --y)
            for (int x = 0; x < Width; ++x)
                image.write(reinterpret_cast<const char*>(&pixels[(y * Width + x) * 4]), 3);
    }

    struct Sample
    {
        VisibilityStatistics Visibility;
        double CompleteMs = 0.0;
    };
}

int main(int argc, char** argv)
{
    try
    {
        const std::filesystem::path assets = argc > 1 ? argv[1] : "assets";
        auto window = Window::Create({"Forest benchmark", 320, 180, false});
        const auto backpack = std::make_shared<Model>(assets / "models/backpack/backpack.obj");
        auto scene = Sandbox::CreateForestScene(assets, backpack);
        const auto shaders = assets / "shaders";
        SceneRenderer renderer(shaders / "model.vert", shaders / "model.frag", shaders / "shadow.vert",
            shaders / "shadow.frag");
        Framebuffer target(Width, Height, {.ColorFormat = FramebufferColorFormat::RGBA16F});
        RenderSettings settings;
        const auto capture = [&](int frame) { return RenderSnapshot::Capture(scene, Camera(frame), settings, frame); };
        const auto render = [&](VisibilityMode mode, int frame) {
            settings.Visibility = mode;
            const auto snapshot = capture(frame);
            glFinish();
            const auto start = Clock::now();
            auto result = renderer.Render(snapshot, target);
            glFinish();
            return Sample{result.Visibility, Milliseconds(Clock::now() - start).count()};
        };
        const auto checkModes = [&](int frame) {
            const auto all = render(VisibilityMode::All, frame);
            const auto reference = ReadColor<float>(target, GL_FLOAT);
            const auto picking = ReadPicking(target);
            const auto linear = render(VisibilityMode::Linear, frame);
            if (reference != ReadColor<float>(target, GL_FLOAT) || picking != ReadPicking(target))
                throw std::runtime_error("Linear culling changed the HDR image or picking IDs");
            const auto bvh = render(VisibilityMode::BVH, frame);
            if (reference != ReadColor<float>(target, GL_FLOAT) || picking != ReadPicking(target) ||
                linear.Visibility.CameraItems != bvh.Visibility.CameraItems ||
                linear.Visibility.ShadowDraws != bvh.Visibility.ShadowDraws ||
                linear.Visibility.ColorDraws >= all.Visibility.ColorDraws)
                throw std::runtime_error("BVH image, picking IDs or visibility counts failed validation");
            return bvh.Visibility;
        };
        const auto first = checkModes(0);
        // 移动物体和恢复位置，覆盖同一棵树跨快照 refit 的路径。
        const auto moving = scene.Entities().back().ID;
        auto& transform = *scene.FindTransform(moving);
        const auto original = transform.Position;
        transform.Position = {-0.5F, -2.0F, 19.0F};
        settings.MSAASamples = 4;
        settings.SSAO.Enabled = true;
        checkModes(0);
        transform.Position = original;
        settings.MSAASamples = 1;
        settings.SSAO.Enabled = false;

        if (argc > 2)
        {
            render(VisibilityMode::BVH, 0);
            const ToneMapPass toneMap(shaders / "tonemap.vert", shaders / "tonemap.frag");
            Framebuffer display(Width, Height, {.EnablePicking = false, .EnableDepth = false});
            toneMap.Render(target, display, 0.0F);
            SavePreview(argv[2], display);
        }
        constexpr std::array modes{VisibilityMode::All, VisibilityMode::Linear, VisibilityMode::BVH};
        for (auto mode : modes)
            for (int frame = 0; frame < 3; ++frame)
                render(mode, frame);

        constexpr int frameCount = 24;
        std::array<Sample, modes.size()> sums{};
        for (int frame = 0; frame < frameCount; ++frame)
            for (std::size_t offset = 0; offset < modes.size(); ++offset)
            {
                // 轮换同一镜头下的运行顺序，避免固定先后顺序偏向某个模式。
                const auto index = (static_cast<std::size_t>(frame) + offset) % modes.size();
                const auto sample = render(modes[index], frame);
                auto& sum = sums[index];
                sum.Visibility.CameraItems += sample.Visibility.CameraItems;
                sum.Visibility.CameraBoxTests += sample.Visibility.CameraBoxTests;
                sum.Visibility.ShadowBoxTests += sample.Visibility.ShadowBoxTests;
                sum.Visibility.ColorDraws += sample.Visibility.ColorDraws;
                sum.Visibility.ShadowDraws += sample.Visibility.ShadowDraws;
                sum.Visibility.PrepareMs += sample.Visibility.PrepareMs;
                sum.Visibility.QueryMs += sample.Visibility.QueryMs;
                sum.CompleteMs += sample.CompleteMs;
                if (sample.Visibility.Rebuilt)
                    throw std::runtime_error("The BVH unexpectedly rebuilt during camera-only movement");
            }
        std::cout << "Forest " << Width << 'x' << Height << " | " << first.Items << " draw items | "
                  << frameCount << " views per mode | "
                  << reinterpret_cast<const char*>(glGetString(GL_RENDERER)) << '\n'
                  << "Initial BVH build (ms): " << first.PrepareMs << '\n'
                  << "Mode   Visible   CameraTests   ShadowTests   ColorDraws   ShadowDraws   PrepareMs   QueryMs   CompleteMs\n"
                  << std::fixed << std::setprecision(3);
        const std::array names{"All", "Linear", "BVH"};
        const auto mean = [](auto value) { return static_cast<double>(value) / frameCount; };
        for (std::size_t i = 0; i < modes.size(); ++i)
        {
            const auto& v = sums[i].Visibility;
            std::cout << names[i] << "   " << mean(v.CameraItems) << "   " << mean(v.CameraBoxTests)
                      << "   " << mean(v.ShadowBoxTests) << "   " << mean(v.ColorDraws) << "   " << mean(v.ShadowDraws)
                      << "   " << mean(v.PrepareMs) << "   " << mean(v.QueryMs) << "   "
                      << mean(sums[i].CompleteMs) << '\n';
        }
        if (glGetError() != GL_NO_ERROR) throw std::runtime_error("OpenGL error during the forest benchmark");
        std::cout << "HDR pixels and picking matched across modes, including the moving-object MSAA + SSAO check.\n";
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
