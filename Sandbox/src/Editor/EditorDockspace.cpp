// 文件职责：用 ImGui DockSpace 与 DockBuilder 建立可吸附的编辑器面板布局。
// 安排中央视口、底部资源区和两侧面板，并提供恢复默认布局的入口。

#include "EditorDockspace.h"

#include <imgui.h>
#include <imgui_internal.h>

namespace Sandbox::EditorDockspace {
namespace {

    void BuildDefaultLayout(ImGuiID root, const ImVec2& size)
    {
        ImGui::DockBuilderRemoveNode(root);
        ImGui::DockBuilderAddNode(root, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(root, size);

        ImGuiID center = root;
        // 先切出底栏，使资源浏览器横跨整个工作区。
        const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.25F, nullptr, &center);
        const ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.20F, nullptr, &center);
        ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.28F, nullptr, &center);
        const ImGuiID rightBottom = ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.36F, nullptr, &right);

        ImGui::DockBuilderDockWindow(Viewport, center);
        ImGui::DockBuilderDockWindow(AnimationPreview, center);
        ImGui::DockBuilderDockWindow(AnimatorGraph, center);
        ImGui::DockBuilderDockWindow(ContentBrowser, bottom);
        ImGui::DockBuilderDockWindow(Hierarchy, left);
        ImGui::DockBuilderDockWindow(Inspector, right);
        ImGui::DockBuilderDockWindow(Debug, rightBottom);
        ImGui::DockBuilderFinish(root);
    }

} // namespace

    void Draw()
    {
        const auto* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::SetNextWindowViewport(viewport->ID);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
        ImGui::Begin("##EditorWorkspace", nullptr,
            ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking |
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
            ImGuiWindowFlags_NoSavedSettings);
        ImGui::PopStyleVar(3);

        bool reset = false;
        if (ImGui::BeginMenuBar())
        {
            if (ImGui::BeginMenu("Layout"))
            {
                reset = ImGui::MenuItem("Reset to Default");
                ImGui::EndMenu();
            }
            ImGui::EndMenuBar();
        }

        const ImGuiID dockspace = ImGui::GetID("EditorDockspace");
        // 只在首次启动或手动重置时分区，用户之后可以自由拖拽。
        if (reset || !ImGui::DockBuilderGetNode(dockspace))
            BuildDefaultLayout(dockspace, ImGui::GetContentRegionAvail());

        // 必须在可停靠面板之前提交，每帧保持工作区有效。
        ImGui::DockSpace(dockspace);
        ImGui::End();
    }

} // namespace Sandbox::EditorDockspace
