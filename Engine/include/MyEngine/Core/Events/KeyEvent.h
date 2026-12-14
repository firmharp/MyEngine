// 文件职责：定义键盘按下、松开和字符输入事件，保存键码、重复状态或输入字符。
// 用于离散键盘操作和文本输入，与 Input 的实时按键状态轮询配合使用。

#pragma once

#include <MyEngine/Core/Events/Event.h>
#include <MyEngine/Core/KeyCodes.h>

namespace MyEngine {

// 键盘事件公共数据：逻辑键码、平台扫描码、Shift/Ctrl 等修饰位。
class KeyEvent : public Event
{
public:
    [[nodiscard]] KeyCode Key() const { return m_Key; }
    [[nodiscard]] int Scancode() const { return m_Scancode; }
    [[nodiscard]] int Modifiers() const { return m_Modifiers; }
    [[nodiscard]] std::uint32_t GetCategoryFlags() const override
    { return EventCategoryInput | EventCategoryKeyboard; }
protected:
    KeyEvent(KeyCode key, int scancode, int modifiers)
        : m_Key(key), m_Scancode(scancode), m_Modifiers(modifiers) {}
private:
    KeyCode m_Key;
    int m_Scancode, m_Modifiers;
};

// repeat 区分首次按下与长按触发的自动重复。
class KeyPressedEvent final : public KeyEvent
{
public:
    KeyPressedEvent(KeyCode key, bool repeat = false, int scancode = 0, int modifiers = 0)
        : KeyEvent(key, scancode, modifiers), m_Repeat(repeat) {}
    static EventType StaticType() { return EventType::KeyPressed; }
    EventType GetEventType() const override { return StaticType(); }
    std::string_view GetName() const override { return "KeyPressed"; }
    [[nodiscard]] bool IsRepeat() const { return m_Repeat; }
private:
    bool m_Repeat;
};

// 按键释放事件；与按下分开便于维护按键状态。
class KeyReleasedEvent final : public KeyEvent
{
public:
    KeyReleasedEvent(KeyCode key, int scancode = 0, int modifiers = 0)
        : KeyEvent(key, scancode, modifiers) {}
    static EventType StaticType() { return EventType::KeyReleased; }
    EventType GetEventType() const override { return StaticType(); }
    std::string_view GetName() const override { return "KeyReleased"; }
};

// 文本输入携带 Unicode 码点，与物理按键不同，不应直接当作 ASCII 字符。
class KeyTypedEvent final : public Event
{
public:
    explicit KeyTypedEvent(std::uint32_t codepoint) : m_Codepoint(codepoint) {}
    static EventType StaticType() { return EventType::KeyTyped; }
    EventType GetEventType() const override { return StaticType(); }
    std::string_view GetName() const override { return "KeyTyped"; }
    std::uint32_t GetCategoryFlags() const override
    { return EventCategoryInput | EventCategoryKeyboard; }
    [[nodiscard]] std::uint32_t Codepoint() const { return m_Codepoint; }
private:
    std::uint32_t m_Codepoint;
};

} // namespace MyEngine
