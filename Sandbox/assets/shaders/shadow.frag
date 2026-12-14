// 文件职责：写入阴影深度。点光记录归一化径向距离，方向光和聚光灯使用投影深度。
#version 330 core
in vec3 WorldPosition;
uniform int radialDepth;
uniform vec3 lightPosition;
uniform float lightFar;
// 点光保存归一化径向距离，二维阴影保持投影深度，两种比较不能混用。
void main()
{
    gl_FragDepth = radialDepth == 1 ? length(WorldPosition - lightPosition) / lightFar : gl_FragCoord.z;
}
