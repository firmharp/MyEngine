// 文件职责：从线性 HDR 场景提取高亮，并将每个 2×2 区域降采样为一个像素。
// 先逐像素应用软阈值再平均，保留面积很小的强高光。
#version 330 core

uniform sampler2D u_Source;
uniform float u_Threshold;
uniform float u_Knee;
layout(location = 0) out vec4 FragColor;

vec3 ExtractBright(vec3 color)
{
    color = clamp(color, vec3(0.0), vec3(65504.0));
    float brightness = max(color.r, max(color.g, color.b));
    float excess = brightness - u_Threshold;
    float contribution = max(excess, 0.0);
    if (u_Knee > 0.00001)
    {
        float soft = clamp(excess + u_Knee, 0.0, 2.0 * u_Knee);
        contribution = max(contribution, soft * soft / (4.0 * u_Knee));
    }

    // RGB 共用一个比例，保留高光本身的颜色。
    return color * (contribution / max(brightness, 0.00001));
}

void main()
{
    ivec2 first = ivec2(gl_FragCoord.xy) * 2;
    ivec2 sourceSize = textureSize(u_Source, 0);
    vec3 sum = vec3(0.0);
    float sampleCount = 0.0;
    for (int y = 0; y < 2; ++y)
    {
        for (int x = 0; x < 2; ++x)
        {
            ivec2 pixel = first + ivec2(x, y);
            if (all(lessThan(pixel, sourceSize)))
            {
                sum += ExtractBright(texelFetch(u_Source, pixel, 0).rgb);
                sampleCount += 1.0;
            }
        }
    }
    FragColor = vec4(sum / sampleCount, 1.0);
}
