// 文件职责：定义窗口关闭、逻辑尺寸变化和焦点变化等应用级事件。
// 这些事件由窗口平台层产生，供 Application 与各个 Layer 查询类型和读取参数。

#pragma once

#include <MyEngine/Core/Events/Event.h>

#include <cstdint>

namespace MyEngine {

class WindowFocusEvent final : public Event
{
public:
    explicit WindowFocusEvent(bool focused) : m_Focused(focused) {}
    static EventType StaticType() { return EventType::WindowFocus; }

    [[nodiscard]] EventType GetEventType() const override { return StaticType(); }
    [[nodiscard]] std::string_view GetName() const override { return "WindowFocus"; }
    [[nodiscard]] std::uint32_t GetCategoryFlags() const override { return EventCategoryApplication; }
    [[nodiscard]] bool Focused() const { return m_Focused; }

private:
    bool m_Focused;
};

// 关闭请求不携带额外数据，由 Application 优先处理并结束主循环。
class WindowCloseEvent final : public Event
{
public:
    static EventType StaticType() { return EventType::WindowClose; }

    [[nodiscard]] EventType GetEventType() const override { return StaticType(); }
    [[nodiscard]] std::string_view GetName() const override { return "WindowClose"; }
    [[nodiscard]] std::uint32_t GetCategoryFlags() const override
    {
        return EventCategoryApplication;
    }
};

// 保存逻辑窗口宽高的值，不依赖 GLFW 回调参数的生命周期。
class WindowResizeEvent final : public Event
{
public:
    WindowResizeEvent(std::uint32_t width, std::uint32_t height)
        : m_Width(width), m_Height(height)
    {
    }

    static EventType StaticType() { return EventType::WindowResize; }

    [[nodiscard]] EventType GetEventType() const override { return StaticType(); }
    [[nodiscard]] std::string_view GetName() const override { return "WindowResize"; }
    [[nodiscard]] std::uint32_t GetCategoryFlags() const override
    {
        return EventCategoryApplication;
    }

    [[nodiscard]] std::uint32_t Width() const { return m_Width; }
    [[nodiscard]] std::uint32_t Height() const { return m_Height; }

private:
    std::uint32_t m_Width;
    std::uint32_t m_Height;
};

} // namespace MyEngine
