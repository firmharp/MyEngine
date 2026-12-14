// 文件职责：为各几何通道计算同一个从网格局部到资产空间的顶点变换。
layout(location = 4) in uvec4 aJoints;
layout(location = 5) in vec4 aWeights;
uniform bool useSkinning;
uniform mat4 meshToAsset;
uniform mat4 boneMatrices[48]; // 与 CPU 的 MaxSkinJoints 一致。

mat4 vertexToAsset()
{
    if (!useSkinning || dot(aWeights, vec4(1.0)) == 0.0)
        return meshToAsset;
    return aWeights.x * boneMatrices[aJoints.x]
         + aWeights.y * boneMatrices[aJoints.y]
         + aWeights.z * boneMatrices[aJoints.z]
         + aWeights.w * boneMatrices[aJoints.w];
}
