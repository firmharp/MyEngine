// 文件职责：将一个动画片段采样到私有预览场景，离屏绘制并在 ImGui 中显示。
#include "AnimationPreview.h"
#include "EditorDockspace.h"

#include <MyEngine/Renderer/Framebuffer.h>
#include <MyEngine/Renderer/Model.h>
#include <MyEngine/Renderer/SceneRenderer.h>
#include <MyEngine/Renderer/ToneMapPass.h>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace Sandbox {
    AnimationPreview::AnimationPreview() = default;
    AnimationPreview::~AnimationPreview() = default;

    void AnimationPreview::Open(std::shared_ptr<const MyEngine::Model> model)
    {
        if (m_Player.Playback().Asset != model)
        {
            m_Player.Bind(std::move(model));
            const auto& asset = m_Player.Playback().Asset;
            if (asset && !asset->Clips().empty())
                m_Player.Play(0, m_Loop);
            m_Playing = false;
        }
        m_Open = true;
        m_Focus = true;
    }

    void AnimationPreview::Reset()
    {
        m_Player.Bind(nullptr);
        m_Display.reset();
        m_HDR.reset();
        m_Open = m_Focus = m_Playing = false;
    }

    void AnimationPreview::Draw(MyEngine::SceneRenderer& renderer, MyEngine::ToneMapPass& toneMap)
    {
        if (!m_Open) return;
        if (std::exchange(m_Focus, false)) ImGui::SetNextWindowFocus();
        ImGui::SetNextWindowSize({680, 520}, ImGuiCond_FirstUseEver);
        if (ImGui::Begin(EditorDockspace::AnimationPreview, &m_Open))
        {
            if (!m_Player.HasClip())
            {
                ImGui::TextUnformatted("Select a model with animations in Content Browser.");
                ImGui::End();
                return;
            }
            const auto& playback = m_Player.Playback();
            const auto& model = playback.Asset;
            const auto& clips = model->Clips();
            const auto path = model->SourcePath().filename().u8string();
            const std::string name(path.begin(), path.end());
            ImGui::TextUnformatted(name.c_str());
            if (ImGui::BeginCombo("Clip", clips[playback.ClipIndex].Name.c_str()))
            {
                for (std::size_t i = 0; i < clips.size(); ++i)
                {
                    ImGui::PushID(static_cast<int>(i));
                    if (ImGui::Selectable(clips[i].Name.c_str(), playback.ClipIndex == i))
                    {
                        if (playback.ClipIndex == i) m_Player.Seek(0.0);
                        else m_Player.Play(i, m_Loop);
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            const auto& clip = clips[playback.ClipIndex];
            const float duration = static_cast<float>(clip.Duration);
            if (ImGui::Button(m_Playing ? "Pause" : "Play Clip"))
            {
                m_Playing = !m_Playing;
                if (m_Playing && playback.Seconds >= clip.Duration) m_Player.Seek(0.0);
            }
            ImGui::SameLine();
            if (ImGui::Button("Rewind"))
            {
                m_Player.Seek(0.0);
                m_Playing = false;
            }
            ImGui::SameLine();
            if (ImGui::Checkbox("Loop", &m_Loop))
                m_Player.Play(playback.ClipIndex, m_Loop);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(110.0F);
            ImGui::SliderFloat("Speed", &m_Speed, 0.1F, 2.0F, "%.1fx");
            if (m_Playing && duration > 0.0F)
            {
                m_Player.Update(ImGui::GetIO().DeltaTime * m_Speed);
                if (m_Player.Finished()) m_Playing = false;
            }
            float time = static_cast<float>(playback.Seconds);
            if (ImGui::SliderFloat("Timeline", &time, 0.0F, duration, "%.3f s",
                    ImGuiSliderFlags_AlwaysClamp))
            {
                m_Playing = false;
                m_Player.Seek(time >= duration ? clip.Duration : time);
            }
            ImGui::SliderFloat("Orbit", &m_Yaw, -180.0F, 180.0F, "%.0f deg",
                ImGuiSliderFlags_AlwaysClamp);

            const auto available = ImGui::GetContentRegionAvail();
            constexpr int width = 640, height = 420;
            constexpr float aspect = static_cast<float>(width) / height;
            const float displayWidth = std::min(available.x, available.y * aspect);
            if (displayWidth >= 8.0F)
            {
                if (!m_HDR)
                    m_HDR = std::make_unique<MyEngine::Framebuffer>(width, height,
                        MyEngine::FramebufferOptions{.ColorFormat = MyEngine::FramebufferColorFormat::RGBA16F,
                            .EnablePicking = false});
                if (!m_Display)
                    m_Display = std::make_unique<MyEngine::Framebuffer>(width, height,
                        MyEngine::FramebufferOptions{.EnablePicking = false, .EnableDepth = false});

                MyEngine::Scene preview;
                const auto id = preview.CreateEntity("Animation Preview", {}, model);
                std::unordered_map<MyEngine::EntityID, MyEngine::AnimationPlayback> poses;
                poses.emplace(id, playback);
                // 使用绑定姿势的包围盒构图，避免镜头跟着每一帧的包围盒晃动。
                const auto center = (model->BoundsMin() + model->BoundsMax()) * 0.5F;
                const float radius = std::max(0.1F, glm::length(model->BoundsMax() - model->BoundsMin()) * 0.5F);
                const float angle = glm::radians(m_Yaw);
                MyEngine::RenderCamera camera;
                camera.Position = center + radius * glm::vec3(3.5F * std::sin(angle), 0.65F, 3.5F * std::cos(angle));
                camera.View = glm::lookAt(camera.Position, center, glm::vec3(0, 1, 0));
                camera.Projection = glm::perspective(glm::radians(40.0F), aspect, radius * 0.05F, radius * 10.0F);
                MyEngine::RenderSettings settings;
                settings.EnablePicking = false;
                settings.ClearColor = {0.035F, 0.042F, 0.057F, 1.0F};
                settings.DefaultLight.Shadows.Enabled = false;
                (void)renderer.Render(MyEngine::RenderSnapshot::Capture(preview, camera, settings, 0, &poses), *m_HDR);
                toneMap.Render(*m_HDR, *m_Display, 0.0F);
                const auto texture = reinterpret_cast<ImTextureID>(
                    static_cast<std::uintptr_t>(m_Display->ColorTextureID()));
                ImGui::Image(texture, {displayWidth, displayWidth / aspect}, {0, 1}, {1, 0});
            }
        }
        ImGui::End();
    }
}
