// 文件职责：保存观察空间几何法线。深度由 OpenGL 写入同一像素的深度纹理。
#version 330 core

in vec3 ViewNormal;
layout(location = 0) out vec4 FragColor;

void main()
{
    float normalLength2 = dot(ViewNormal, ViewNormal);
    vec3 normal = normalLength2 > 1e-10 ? ViewNormal * inversesqrt(normalLength2) : vec3(0.0);
    FragColor = vec4(normal, 1.0);
}
