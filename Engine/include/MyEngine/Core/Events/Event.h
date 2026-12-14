// 文件职责：定义事件类型、分类标记、Event 基类和类型化 EventDispatcher。
// 为窗口与输入事件提供统一接口，并根据具体事件类型调用对应处理函数。

#pragma once

#include <cstdint>
#include <functional>
#include <string_view>
#include <utility>

namespace MyEngine {

// 具体事件类型；派生事件的 StaticType 与 GetEventType 必须保持一致。
enum class EventType
{
    None = 0,
    WindowClose,
    WindowResize,
    AppTick,
    KeyPressed,
    KeyReleased,
    KeyTyped,
    MouseMoved,
    MouseScrolled,
    MouseButtonPressed,
    MouseButtonReleased,
    WindowFocus
};

// 位标记支持一个事件同时属于多个类别，例如 Input | Keyboard。
enum EventCategory : std::uint32_t
{
    EventCategoryNone = 0,
    EventCategoryApplication = 1U << 0U,
    EventCategoryInput = 1U << 1U,
    EventCategoryKeyboard = 1U << 2U,
    EventCategoryMouse = 1U << 3U
};

class Event
{
public:
    virtual ~Event() = default;

    // 消费标志：设为 true 后，应用停止向更底层 Layer 传播。
    bool Handled = false;

    [[nodiscard]] virtual EventType GetEventType() const = 0;
    [[nodiscard]] virtual std::string_view GetName() const = 0;
    [[nodiscard]] virtual std::uint32_t GetCategoryFlags() const = 0;

    [[nodiscard]] bool IsInCategory(EventCategory category) const
    {
        return (GetCategoryFlags() & static_cast<std::uint32_t>(category)) != 0U;
    }
};

// 只借用已有事件，不拥有也不复制事件；按具体类型调用匹配的处理函数。
class EventDispatcher
{
public:
    explicit EventDispatcher(Event& event)
        : m_Event(event)
    {
    }

    template <typename TEvent, typename TFunction>
    bool Dispatch(TFunction&& function)
    {
        // 类型不匹配时不调用 handler，避免把事件错误转换成另一种类型。
        if (m_Event.GetEventType() != TEvent::StaticType())
            return false;

        // handler 返回值表示是否消费，|= 保留之前已有的 Handled=true。
        // 类型标签匹配后 static_cast 才成立，派生类必须遵守标签约定。
        m_Event.Handled |= std::invoke(
            std::forward<TFunction>(function), static_cast<TEvent&>(m_Event));
        // Dispatch 的返回值仅表示类型匹配，与 handler 的消费结果不同。
        return true;
    }

private:
    Event& m_Event;
};

} // namespace MyEngine
