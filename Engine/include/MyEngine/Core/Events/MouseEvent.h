// 文件职责：定义鼠标移动、滚轮和鼠标按键事件，保存对应坐标、滚动量与按钮编号。
// 将窗口回调中的鼠标信息传给编辑器相机、视口交互和游戏 Layer。

#pragma once

#include <MyEngine/Core/Events/Event.h>

namespace MyEngine {

// 内容区左上角为原点，x 向右、y 向下，单位是逻辑窗口坐标。
class MouseMovedEvent final : public Event
{
public:
    MouseMovedEvent(double x, double y) : m_X(x), m_Y(y) {}
    static EventType StaticType() { return EventType::MouseMoved; }
    EventType GetEventType() const override { return StaticType(); }
    std::string_view GetName() const override { return "MouseMoved"; }
    std::uint32_t GetCategoryFlags() const override
    { return EventCategoryInput | EventCategoryMouse; }
    [[nodiscard]] double X() const { return m_X; }
    [[nodiscard]] double Y() const { return m_Y; }
private:
    double m_X, m_Y;
};

// 滚轮偏移可包含小数，同时保留横向和纵向滚动量。
class MouseScrolledEvent final : public Event
{
public:
    MouseScrolledEvent(double xOffset, double yOffset) : m_XOffset(xOffset), m_YOffset(yOffset) {}
    static EventType StaticType() { return EventType::MouseScrolled; }
    EventType GetEventType() const override { return StaticType(); }
    std::string_view GetName() const override { return "MouseScrolled"; }
    std::uint32_t GetCategoryFlags() const override
    { return EventCategoryInput | EventCategoryMouse; }
    [[nodiscard]] double XOffset() const { return m_XOffset; }
    [[nodiscard]] double YOffset() const { return m_YOffset; }
private:
    double m_XOffset, m_YOffset;
};

// 鼠标按钮公共数据，修饰键位与键盘回调一致。
class MouseButtonEvent : public Event
{
public:
    [[nodiscard]] int Button() const { return m_Button; }
    [[nodiscard]] int Modifiers() const { return m_Modifiers; }
    std::uint32_t GetCategoryFlags() const override
    { return EventCategoryInput | EventCategoryMouse; }
protected:
    MouseButtonEvent(int button, int modifiers) : m_Button(button), m_Modifiers(modifiers) {}
private:
    int m_Button, m_Modifiers;
};

// 按钮按下，Button 可与 MyEngine::MouseButton 中的常量比较。
class MouseButtonPressedEvent final : public MouseButtonEvent
{
public:
    explicit MouseButtonPressedEvent(int button, int modifiers = 0) : MouseButtonEvent(button, modifiers) {}
    static EventType StaticType() { return EventType::MouseButtonPressed; }
    EventType GetEventType() const override { return StaticType(); }
    std::string_view GetName() const override { return "MouseButtonPressed"; }
};

// 按钮释放。
class MouseButtonReleasedEvent final : public MouseButtonEvent
{
public:
    explicit MouseButtonReleasedEvent(int button, int modifiers = 0) : MouseButtonEvent(button, modifiers) {}
    static EventType StaticType() { return EventType::MouseButtonReleased; }
    EventType GetEventType() const override { return StaticType(); }
    std::string_view GetName() const override { return "MouseButtonReleased"; }
};

} // namespace MyEngine
