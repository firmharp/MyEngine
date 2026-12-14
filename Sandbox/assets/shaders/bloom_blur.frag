// 文件职责：沿水平或垂直方向对半分辨率亮部图做高斯模糊。
// 同一着色器执行两遍，依次扩散横向与纵向光晕。
#version 330 core

in vec2 UV;
uniform sampler2D u_Source;
uniform bool u_Horizontal;
uniform float u_Radius;
layout(location = 0) out vec4 FragColor;

const float Weights[5] = float[](0.227027, 0.194595, 0.121622, 0.054054, 0.016216);

void main()
{
    vec2 direction = u_Horizontal ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    vec2 stepUV = direction * u_Radius / vec2(textureSize(u_Source, 0));
    vec3 color = texture(u_Source, UV).rgb * Weights[0];
    for (int i = 1; i <= 4; ++i)
    {
        vec2 offset = stepUV * float(i);
        color += texture(u_Source, UV + offset).rgb * Weights[i];
        color += texture(u_Source, UV - offset).rgb * Weights[i];
    }
    FragColor = vec4(color, 1.0);
}
