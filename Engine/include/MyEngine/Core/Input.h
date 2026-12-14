// 文件职责：声明静态输入轮询接口，用于查询键盘和鼠标按钮当前是否按住。
// 客户端通过引擎接口读取连续输入，具体 GLFW 查询实现在平台层完成。

#pragma once

#include <MyEngine/Core/KeyCodes.h>

namespace MyEngine {

// 游戏通过引擎接口查询输入状态，不需要直接使用 GLFW。
class Input
{
public:
    // 查询指定按键当前是否按住；具体实现由 GLFW 平台层提供。
    static bool IsKeyPressed(KeyCode key);
    // 查询鼠标按钮是否仍被按住。
    static bool IsMouseButtonPressed(int button);
};

} // namespace MyEngine
