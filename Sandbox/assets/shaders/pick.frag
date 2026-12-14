// 文件职责：在 MSAA 场景的独立单采样拾取通道中写入实体绘制编号。
#version 330 core

layout(location = 1) out int PickIndex;
uniform int pickIndex;

void main()
{
    PickIndex = pickIndex;
}
