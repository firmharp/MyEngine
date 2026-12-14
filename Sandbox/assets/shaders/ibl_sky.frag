// 文件职责：重建相机视线，绘制 HDR 或程序天空与远景雾，并输出背景拾取编号。
#version 330 core

#include "atmosphere.glsl"

in vec2 v_UV;
uniform samplerCube u_Environment;
uniform mat4 u_InverseViewProjection;
uniform mat4 u_WorldToEnvironment;
uniform float u_Intensity;
uniform vec3 u_CameraPosition;
uniform vec3 u_SunDirection;
uniform vec3 u_SunColor;
layout(location = 0) out vec4 FragColor;
layout(location = 1) out int PickIndex;

void main()
{
    vec2 ndc = v_UV * 2.0 - 1.0;
    vec4 nearPoint = u_InverseViewProjection * vec4(ndc, -1.0, 1.0);
    vec4 farPoint = u_InverseViewProjection * vec4(ndc, 1.0, 1.0);
    vec3 farOffset = farPoint.xyz / farPoint.w;
    vec3 direction = normalize(farOffset - nearPoint.xyz / nearPoint.w);
    vec3 color;
    if (u_ProceduralSky)
    {
        color = SampleSkyGradient(direction.y);
        float alignment = clamp(dot(direction, u_SunDirection), 0.0, 1.0);
        float disc = smoothstep(0.99989, 0.99994, alignment);
        float glow = pow(alignment, 160.0);
        color += u_SunColor * (disc * 12.0 + glow * 0.4);
    }
    else
        color = texture(u_Environment, mat3(u_WorldToEnvironment) * direction).rgb;
    // 把投影远平面作为天空雾的距离上限，天空方向取样本身仍只随相机旋转。
    color = ApplyHeightFog(color * u_Intensity, u_CameraPosition, u_CameraPosition + farOffset);
    FragColor = vec4(color, 1.0);
    PickIndex = -1;
}
