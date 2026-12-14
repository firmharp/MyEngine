// 文件职责：封装每帧时间间隔，并提供秒和毫秒两种读取方式。
// 用于按帧间隔更新相机、脚本和运行时，减少不同帧率带来的运动速度差异。

#pragma once

namespace MyEngine {

// 以秒存储帧间隔，明确单位；运动通常使用 速度 * Seconds()。
class Timestep
{
public:
    // 禁止把普通 float 隐式当作时间，调用处需明确构造 Timestep。
    explicit Timestep(float seconds = 0.0F)
        : m_Seconds(seconds)
    {
    }

    [[nodiscard]] float Seconds() const { return m_Seconds; }
    [[nodiscard]] float Milliseconds() const { return m_Seconds * 1000.0F; }

private:
    float m_Seconds;
};

} // namespace MyEngine
