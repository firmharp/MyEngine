// 文件职责：将鼠标位移转换为偏航和俯仰，并按当前朝向及帧间隔执行 WASD 移动。
// 由同一套相机姿态生成观察与透视投影矩阵，保持移动方向与画面朝向一致。

#include "EditorCamera.h"

#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace Sandbox {
namespace {

    const glm::vec3 WorldUp{0.0F, 1.0F, 0.0F};

} // namespace

    void CameraLook::SetAngles(float yaw, float pitch)
    {
        m_Yaw = std::remainder(yaw, 360.0F);
        m_Pitch = std::clamp(pitch, -89.0F, 89.0F);
        ResetMouseReference();
    }

    void CameraLook::OnMouseMoved(double x, double y)
    {
        const glm::dvec2 position{x, y};
        if (m_LastMousePosition)
        {
            const glm::dvec2 delta = position - *m_LastMousePosition;
            // 窗口坐标向下增加，取反后向上移动鼠标对应抬头。
            constexpr float sensitivity = 0.1F;
            m_Yaw = std::remainder(m_Yaw + static_cast<float>(delta.x) * sensitivity, 360.0F);
            m_Pitch = std::clamp(m_Pitch - static_cast<float>(delta.y) * sensitivity, -89.0F, 89.0F);
        }
        // 捕获后的第一次移动只记录基准坐标。
        m_LastMousePosition = position;
    }

    void EditorCamera::Move(float right, float forward, MyEngine::Timestep timestep)
    {
        // 与视图矩阵共用方向。W/S 跟随俯仰，A/D 沿画面的左右方向平移。
        const glm::vec3 viewForward = m_Look.Forward();
        const glm::vec3 viewRight = glm::normalize(glm::cross(viewForward, WorldUp));
        const glm::vec3 direction = viewForward * forward + viewRight * right;
        const float length = glm::length(direction);
        if (length > 0.0F)
            m_Position += (direction / length) * (m_MoveSpeed * timestep.Seconds());
    }

    glm::vec3 CameraLook::Forward() const
    {
        const float yaw = glm::radians(m_Yaw);
        const float pitch = glm::radians(m_Pitch);
        return {
            std::cos(yaw) * std::cos(pitch),
            std::sin(pitch),
            std::sin(yaw) * std::cos(pitch)};
    }

    MyEngine::PlayerInput ReadPlayerControls(const CameraLook& look, bool windowFocused)
    {
        // 常规控件获得焦点也可能设置 WantCaptureKeyboard。只有文本编辑、
        // 弹出面板或窗口失焦时暂停玩家按键，避免点击 Play 后无法移动。
        if (!windowFocused || ImGui::GetIO().WantTextInput ||
            ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
            return {};

        const float right = float(ImGui::IsKeyDown(ImGuiKey_D)) - float(ImGui::IsKeyDown(ImGuiKey_A));
        const float forward = float(ImGui::IsKeyDown(ImGuiKey_W)) - float(ImGui::IsKeyDown(ImGuiKey_S));
        auto heading = look.Forward();
        heading.y = 0.0F;
        heading = glm::normalize(heading);
        return {heading * forward + glm::cross(heading, WorldUp) * right,
            ImGui::IsKeyPressed(ImGuiKey_Space, false),
            ImGui::IsKeyDown(ImGuiKey_LeftShift) || ImGui::IsKeyDown(ImGuiKey_RightShift)};
    }

    MyEngine::RenderCamera EditorCamera::BuildRenderCamera(float aspect) const
    {
        return {
            glm::lookAt(m_Position, m_Position + m_Look.Forward(), WorldUp),
            glm::perspective(glm::radians(45.0F), aspect, 0.1F, 195.0F),
            m_Position};
    }

} // namespace Sandbox
