// 文件职责：使用顶点编号生成全屏三角形与采样 UV，供色调映射和 Bloom 全屏绘制复用。
#version 330 core

out vec2 UV;

void main()
{
    vec2 position = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    UV = position;
    gl_Position = vec4(position * 2.0 - 1.0, 0.0, 1.0);
}
