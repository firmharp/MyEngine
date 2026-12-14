// 文件职责：以场景相机预绘制不透明网格，输出裁剪空间位置和观察空间几何法线。
#version 330 core

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
#include "skinning.glsl"
uniform mat4 transform;
uniform mat4 viewMatrix;
uniform mat4 projectionMatrix;
out vec3 ViewNormal;

void main()
{
    mat4 localToView = viewMatrix * transform * vertexToAsset();
    gl_Position = projectionMatrix * localToView * vec4(aPos, 1.0);
    ViewNormal = transpose(inverse(mat3(localToView))) * aNormal;
}
