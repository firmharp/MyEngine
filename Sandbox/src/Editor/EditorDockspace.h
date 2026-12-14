// 文件职责：声明编辑器停靠空间与默认布局操作，并集中定义各面板名称。
// 让视口、资源浏览器、层级、属性和调试面板使用一致的停靠标识。

#pragma once

namespace Sandbox::EditorDockspace {

    // DockBuilder 按窗口名分配位置，与各面板的 Begin 使用同一组名称。
    inline constexpr char Viewport[] = "Scene Viewport";
    inline constexpr char AnimationPreview[] = "Animation Preview";
    inline constexpr char AnimatorGraph[] = "Animator Graph";
    inline constexpr char ContentBrowser[] = "Content Browser";
    inline constexpr char Hierarchy[] = "Scene Hierarchy";
    inline constexpr char Inspector[] = "Inspector";
    inline constexpr char Debug[] = "MyEngine Debug";

    void Draw();

} // namespace Sandbox::EditorDockspace
