// 文件职责：变换模型顶点到裁剪空间，并传递世界空间位置、法线、切线、UV 和视空间深度。
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in vec4 aTangent;
#include "skinning.glsl"


out vec2 TexCoords;
out vec3 Normal;
out vec4 WorldTangent;
out vec3 FragPos;
out float ViewDepth;

uniform mat4 transform;
uniform mat4 viewMatrix;
uniform mat4 projectionMatrix;



void main()
{
    mat4 localToWorld = transform * vertexToAsset();
    vec4 world = localToWorld * vec4(aPos, 1.0);
    vec4 view = viewMatrix * world;
    gl_Position = projectionMatrix * view;
    ViewDepth = -view.z;
    TexCoords = aUV;
    mat3 modelLinear = mat3(localToWorld);
    Normal = transpose(inverse(modelLinear)) * aNormal;
    float mirrorSign = determinant(modelLinear) < 0.0 ? -1.0 : 1.0;
    WorldTangent = vec4(modelLinear * aTangent.xyz, aTangent.w * mirrorSign);
    FragPos = world.xyz;
}
