// 文件职责：生成用于 IBL 预计算和天空盒绘制的全屏三角形，同时按指定 Cubemap 面输出采样方向。
#version 330 core

// 一个三角形覆盖视口。Cubemap 朝向按 OpenGL 的 s/t 约定生成。
uniform int u_Face;
out vec2 v_UV;
out vec3 v_CubeDirection;

void main()
{
    vec2 uv = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_UV = uv;
    vec2 p = uv * 2.0 - 1.0;
    gl_Position = vec4(p, 1.0, 1.0);

    if      (u_Face == 0) v_CubeDirection = vec3(1.0, -p.y, -p.x);
    else if (u_Face == 1) v_CubeDirection = vec3(-1.0, -p.y, p.x);
    else if (u_Face == 2) v_CubeDirection = vec3(p.x, 1.0, p.y);
    else if (u_Face == 3) v_CubeDirection = vec3(p.x, -1.0, -p.y);
    else if (u_Face == 4) v_CubeDirection = vec3(p.x, -p.y, 1.0);
    else                  v_CubeDirection = vec3(-p.x, -p.y, -1.0);
}
