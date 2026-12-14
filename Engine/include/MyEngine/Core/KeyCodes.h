// 文件职责：定义引擎使用的 KeyCode 类型以及键盘、鼠标按钮常量。
// 数值与底层 GLFW 对应，使游戏和编辑器代码无需直接包含 GLFW 头文件。

#pragma once

namespace MyEngine {

// 键码数值与 GLFW 一致，客户端使用引擎常量，不需要包含 GLFW 头文件。
using KeyCode = int;
namespace Key {
inline constexpr KeyCode Unknown = -1;
inline constexpr KeyCode Space = 32;
inline constexpr KeyCode A = 65, D = 68, S = 83, W = 87;
inline constexpr KeyCode Escape = 256;
inline constexpr KeyCode Enter = 257;
inline constexpr KeyCode Right = 262, Left = 263, Down = 264, Up = 265;
}
namespace MouseButton {
inline constexpr int Left = 0, Right = 1, Middle = 2;
}

} // namespace MyEngine
