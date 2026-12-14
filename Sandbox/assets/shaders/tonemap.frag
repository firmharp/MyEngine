// 文件职责：合成线性 HDR 场景颜色和可选 Bloom 光晕，再应用曝光、色调映射及 sRGB 编码。
#version 330 core

in vec2 UV;
out vec4 FragColor;
uniform sampler2D u_HDRColor;
uniform sampler2D u_BloomColor;
uniform bool u_UseBloom;
uniform float u_BloomIntensity;
uniform float u_ExposureEV;

vec3 LinearToSRGB(vec3 value)
{
    return mix(1.055 * pow(value, vec3(1.0 / 2.4)) - 0.055, 12.92 * value,
        lessThanEqual(value, vec3(0.0031308)));
}

void main()
{
    vec3 hdr = max(texture(u_HDRColor, UV).rgb, vec3(0.0));
    if (u_UseBloom)
        hdr += texture(u_BloomColor, UV).rgb * u_BloomIntensity;
    vec3 exposed = hdr * exp2(u_ExposureEV);
    vec3 mapped = exposed / (vec3(1.0) + exposed);
    FragColor = vec4(LinearToSRGB(mapped), 1.0);
}
