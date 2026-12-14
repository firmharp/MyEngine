// 文件职责：将实体世界位置投影到视口，绘制光源类型图标、方向箭头、聚光锥和相机视锥。
// 检测图标选取，处理视口裁剪与相机后方隐藏，并在运行状态跳过全部编辑标记。

#include "EditorGizmos.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace Sandbox {
    MyEngine::EntityID DrawEditorGizmos(const MyEngine::Scene& scene, const glm::mat4& vp,
        ImVec2 imageMin, ImVec2 imageSize, MyEngine::EntityID selected, bool editorVisible)
    {
        if (!editorVisible || imageSize.x <= 0 || imageSize.y <= 0) return 0;
        auto* draw = ImGui::GetWindowDrawList();
        const ImVec2 max(imageMin.x + imageSize.x, imageMin.y + imageSize.y);
        const auto project = [&](glm::vec3 world, ImVec2& screen) {
            const auto clip = vp * glm::vec4(world, 1);
            if (clip.w <= 0.0001F || clip.z < -clip.w || clip.z > clip.w) return false;
            screen = {imageMin.x + (clip.x / clip.w + 1) * 0.5F * imageSize.x,
                imageMin.y + (1 - clip.y / clip.w) * 0.5F * imageSize.y};
            return std::isfinite(screen.x) && std::isfinite(screen.y);
        };
        const auto mouse = ImGui::GetMousePos();
        const bool mouseInside = mouse.x >= imageMin.x && mouse.x <= max.x &&
            mouse.y >= imageMin.y && mouse.y <= max.y;
        MyEngine::EntityID hovered = 0;
        float nearest = std::numeric_limits<float>::max();
        draw->PushClipRect(imageMin, max, true);
        for (const auto& entity : scene.Entities())
        {
            if (!entity.Light && !entity.Camera) continue;
            ImVec2 center;
            if (!project(entity.Transform.Position, center)) continue;
            if (center.x < imageMin.x || center.x > max.x || center.y < imageMin.y || center.y > max.y) continue;
            const auto color = entity.Camera ? IM_COL32(100, 195, 255, 255) : entity.Light->Enabled ? IM_COL32(255, 210, 85, 255) : IM_COL32(140, 145, 150, 255);
            const float dx = mouse.x - center.x, dy = mouse.y - center.y;
            const float distance = dx * dx + dy * dy;
            if (mouseInside && distance < 18 * 18 && distance < nearest)
            {
                nearest = distance;
                hovered = entity.ID;
            }
            if (entity.ID == selected)
                draw->AddCircle(center, 18, IM_COL32(255, 245, 180, 255), 24, 2);
            draw->AddCircleFilled(center, 14, IM_COL32(28, 31, 38, 220), 24);
            if (entity.Camera)
            {
                draw->AddRect({center.x - 10, center.y - 6}, {center.x + 4, center.y + 6}, color, 2, 0, 2);
                draw->AddTriangle({center.x + 4, center.y - 3}, {center.x + 11, center.y - 8},
                    {center.x + 11, center.y + 8}, color, 2);
                auto pose = entity.Transform;
                pose.Scale = glm::vec3(1); // 和运行时相机保持一致，缩放不影响镜头。
                const auto world = pose.Matrix();
                const auto line = [&](glm::vec3 a, glm::vec3 b) {
                    ImVec2 p, q;
                    if (project(glm::vec3(world * glm::vec4(a, 1)), p) &&
                        project(glm::vec3(world * glm::vec4(b, 1)), q)) draw->AddLine(p, q, color, 2);
                };
                const float length = 1.5F;
                const float h = std::tan(glm::radians(entity.Camera->FovDegrees * 0.5F)) * length;
                const float w = h * imageSize.x / imageSize.y;
                const glm::vec3 corners[] = {{-w,-h,-length}, {w,-h,-length}, {w,h,-length}, {-w,h,-length}};
                for (int i = 0; i < 4; ++i)
                {
                    line(glm::vec3(0), corners[i]);
                    line(corners[i], corners[(i + 1) % 4]);
                }
                line(glm::vec3(0), {0,0,-length});
                line({0,0,-length}, {0.12F,0,-length + 0.25F});
                line({0,0,-length}, {-0.12F,0,-length + 0.25F});
                continue;
            }
            const auto& light = *entity.Light;
            // 不同屏幕图形区分光源类型；固定像素大小便于远距离选取。
            if (light.Type == MyEngine::LightType::Directional)
            {
                draw->AddCircle(center, 6, color, 16, 2);
                for (int i = 0; i < 8; ++i)
                {
                    const float a = i * 0.78539816F;
                    draw->AddLine({center.x + std::cos(a) * 9, center.y + std::sin(a) * 9},
                        {center.x + std::cos(a) * 12, center.y + std::sin(a) * 12}, color, 2);
                }
            }
            else if (light.Type == MyEngine::LightType::Point)
            {
                draw->AddCircle({center.x, center.y - 3}, 7, color, 16, 2);
                draw->AddLine({center.x - 4, center.y + 5}, {center.x + 4, center.y + 5}, color, 2);
                draw->AddLine({center.x - 3, center.y + 9}, {center.x + 3, center.y + 9}, color, 2);
            }
            else
            {
                draw->AddRect({center.x - 9, center.y - 4}, {center.x - 2, center.y + 4}, color, 0, 0, 2);
                draw->AddTriangle({center.x - 1, center.y}, {center.x + 10, center.y - 8},
                    {center.x + 10, center.y + 8}, color, 2);
            }
            if (light.Type == MyEngine::LightType::Point) continue; // 全向点光源没有朝向。
            auto rotation = entity.Transform;
            rotation.Position = glm::vec3(0);
            rotation.Scale = glm::vec3(1);
            const auto direction = glm::normalize(-glm::vec3(rotation.Matrix()[2]));
            const auto origin = entity.Transform.Position;
            const auto end = origin + direction * 1.5F;
            const auto line = [&](glm::vec3 a, glm::vec3 b) {
                ImVec2 p, q;
                if (project(a, p) && project(b, q)) draw->AddLine(p, q, color, 2);
            };
            line(origin, end);
            const auto up = std::abs(direction.y) > 0.99F ? glm::vec3(0,0,1) : glm::vec3(0,1,0);
            const auto right = glm::normalize(glm::cross(direction, up));
            const auto vertical = glm::cross(right, direction);
            line(end, end - direction * 0.3F + right * 0.15F);
            line(end, end - direction * 0.3F - right * 0.15F);
            if (light.Type == MyEngine::LightType::Spot)
            {
                // 短锥体显示发光方向与外锥角，不把整段 Range 铺满视口。
                const float radius = std::tan(glm::radians(light.OuterAngleDegrees)) * 1.5F;
                for (int i = 0; i < 24; ++i)
                {
                    const float a = i * 6.2831853F / 24, b = (i + 1) * 6.2831853F / 24;
                    const auto p = end + radius * (right * std::cos(a) + vertical * std::sin(a));
                    const auto q = end + radius * (right * std::cos(b) + vertical * std::sin(b));
                    line(p, q);
                    if (i % 6 == 0) line(origin, p);
                }
            }
        }
        draw->PopClipRect();
        return hovered;
    }
}
