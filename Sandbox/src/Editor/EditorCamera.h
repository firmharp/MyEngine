// 文件职责：声明编辑器自由相机，保存位置、偏航、俯仰及鼠标输入基准。
// 提供每帧移动、鼠标转向和渲染相机构建接口，视口决定何时接收这些输入。

#pragma once

#include <MyEngine/Core/Timestep.h>
#include <MyEngine/Physics/PlayerController.h>
#include <MyEngine/Renderer/RenderSnapshot.h>

#include <optional>

namespace Sandbox {

    // 编辑器和玩家各自保存一份朝向，但共用鼠标增量和角度约定。
    class CameraLook final
    {
    public:
        void ResetMouseReference() { m_LastMousePosition.reset(); }
        void SetAngles(float yaw, float pitch);
        void OnMouseMoved(double x, double y);
        [[nodiscard]] glm::vec3 Forward() const;
        [[nodiscard]] float Yaw() const { return m_Yaw; }
        [[nodiscard]] float Pitch() const { return m_Pitch; }

    private:
        float m_Yaw = -90.0F;
        float m_Pitch = -12.0F;
        std::optional<glm::dvec2> m_LastMousePosition;
    };

    // 在 ImGui::NewFrame 后读取由窗口键盘事件更新的玩家输入。
    [[nodiscard]] MyEngine::PlayerInput ReadPlayerControls(const CameraLook& look, bool windowFocused);

    // 只维护编辑器相机的姿态。视口负责判断何时捕获鼠标和转发输入。
    class EditorCamera final
    {
    public:
        void ResetMouseReference() { m_Look.ResetMouseReference(); }
        void OnMouseMoved(double x, double y) { m_Look.OnMouseMoved(x, y); }
        void SetPose(glm::vec3 position, float yaw, float pitch)
        {
            m_Position = position;
            m_Look.SetAngles(yaw, pitch);
            m_Look.ResetMouseReference();
        }
        void Move(float right, float forward, MyEngine::Timestep timestep);
        [[nodiscard]] MyEngine::RenderCamera BuildRenderCamera(float aspect) const;

        [[nodiscard]] const glm::vec3& Position() const { return m_Position; }
        [[nodiscard]] float Yaw() const { return m_Look.Yaw(); }
        [[nodiscard]] float Pitch() const { return m_Look.Pitch(); }

    private:
        glm::vec3 m_Position{0.0F, 3.0F, 13.0F};
        CameraLook m_Look;
        float m_MoveSpeed = 5.0F;
    };

} // namespace Sandbox
