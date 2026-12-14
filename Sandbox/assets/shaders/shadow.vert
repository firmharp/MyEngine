// 文件职责：将模型顶点变换到光源裁剪空间，同时传递世界坐标供点光阴影计算径向深度。
#version 330 core
layout(location = 0) in vec3 aPos;
#include "skinning.glsl"
uniform mat4 transform;
uniform mat4 lightSpaceMatrix;
out vec3 WorldPosition;
void main()
{
    vec4 world = transform * vertexToAsset() * vec4(aPos, 1.0);
    WorldPosition = world.xyz;
    gl_Position = lightSpaceMatrix * world;
}
