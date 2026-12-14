// 文件职责：按 Cubemap 面方向查询 HDR 全景图，将线性环境颜色写入对应的立方体贴图面。
#version 330 core

in vec3 v_CubeDirection;
uniform sampler2D u_Panorama;
layout(location = 0) out vec4 FragColor;

void main()
{
    const float PI = 3.14159265359;
    vec3 direction = normalize(v_CubeDirection);
    // stb_image 的首行是北极方向，上传后对应 v = 0。
    vec2 uv = vec2(
        atan(direction.z, direction.x) / (2.0 * PI) + 0.5,
        acos(clamp(direction.y, -1.0, 1.0)) / PI);
    FragColor = vec4(min(texture(u_Panorama, uv).rgb, vec3(65504.0)), 1.0);
}
