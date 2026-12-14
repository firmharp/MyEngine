// 文件职责：预计算漫反射辐照度、按粗糙度分层的 GGX 镜面反射以及 BRDF 查找表。
#version 330 core

in vec2 v_UV;
in vec3 v_CubeDirection;
uniform samplerCube u_Environment;
uniform int u_Pass;
uniform float u_Roughness;
uniform float u_SourceSize;
layout(location = 0) out vec4 FragColor;

const float PI = 3.14159265359;
const uint SAMPLE_COUNT = 512u;

vec2 Hammersley(uint i)
{
    uint bits = (i << 16u) | (i >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return vec2(float(i) / float(SAMPLE_COUNT), float(bits) * 2.3283064365386963e-10);
}

mat3 TangentFrame(vec3 N)
{
    vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(up, N));
    return mat3(T, cross(N, T), N);
}

vec3 SampleGGX(vec2 xi, float alpha2)
{
    float phi = 2.0 * PI * xi.x;
    float cosTheta = sqrt((1.0 - xi.y) / (1.0 - xi.y + alpha2 * xi.y));
    float sinTheta = sqrt(max(1.0 - cosTheta * cosTheta, 0.0));
    return vec3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);
}

vec3 IntegrateDiffuse(vec3 N)
{
    mat3 frame = TangentFrame(N);
    vec3 sum = vec3(0.0);
    for (uint i = 0u; i < SAMPLE_COUNT; ++i)
    {
        vec2 xi = Hammersley(i);
        float phi = 2.0 * PI * xi.x;
        float radius = sqrt(xi.y);
        vec3 sampleDirection = vec3(radius * cos(phi), radius * sin(phi), sqrt(1.0 - xi.y));
        sum += textureLod(u_Environment, frame * sampleDirection, 2.0).rgb;
    }
    // 余弦加权采样的均值对应 E / PI，可直接乘以线性的 albedo。
    return sum / float(SAMPLE_COUNT);
}

vec3 PrefilterSpecular(vec3 N, float roughness)
{
    if (roughness <= 0.0)
        return textureLod(u_Environment, N, 1.0).rgb;

    // Split-sum 预过滤采用 N = V = R，同一粗糙度的结果存入同一 mip。
    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;
    mat3 frame = TangentFrame(N);
    float texelSolidAngle = 4.0 * PI / (6.0 * u_SourceSize * u_SourceSize);
    vec3 sum = vec3(0.0);
    float weight = 0.0;

    for (uint i = 0u; i < SAMPLE_COUNT; ++i)
    {
        vec3 localH = SampleGGX(Hammersley(i), alpha2);
        vec3 H = frame * localH;
        vec3 L = 2.0 * localH.z * H - N;
        float NoL = dot(N, L);
        if (NoL > 0.0)
        {
            float NoH2 = localH.z * localH.z;
            float denom = (1.0 - NoH2) + alpha2 * NoH2;
            float distribution = alpha2 / (PI * denom * denom);
            // PDF = D * NoH / (4 * VoH)，此处 NoH = VoH。
            float pdf = max(distribution * 0.25, 0.000001);
            float sampleSolidAngle = 1.0 / (float(SAMPLE_COUNT) * pdf);
            float lod = max(0.0, 0.5 * log2(sampleSolidAngle / texelSolidAngle));
            sum += textureLod(u_Environment, L, lod).rgb * NoL;
            weight += NoL;
        }
    }

    return sum / max(weight, 0.000001);
}

float SmithG1(float NoX, float alpha2)
{
    return 2.0 * NoX / (NoX + sqrt(alpha2 + (1.0 - alpha2) * NoX * NoX));
}

vec2 IntegrateBrdf(float NoV, float roughness)
{
    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;
    vec3 V = vec3(sqrt(max(1.0 - NoV * NoV, 0.0)), 0.0, NoV);
    float geometryV = SmithG1(NoV, alpha2);
    vec2 sum = vec2(0.0);
    for (uint i = 0u; i < SAMPLE_COUNT; ++i)
    {
        vec3 H = SampleGGX(Hammersley(i), alpha2);
        float VoH = max(dot(V, H), 0.0);
        float NoL = (2.0 * VoH * H - V).z;
        if (NoL > 0.0)
        {
            float visibility = geometryV * SmithG1(NoL, alpha2) * VoH / max(NoV * H.z, 0.000001);
            float fresnel = pow(1.0 - clamp(VoH, 0.0, 1.0), 5.0);
            sum += vec2(1.0 - fresnel, fresnel) * visibility;
        }
    }

    return sum / float(SAMPLE_COUNT);
}

void main()
{
    if (u_Pass == 2)
        FragColor = vec4(IntegrateBrdf(v_UV.x, v_UV.y), 0.0, 1.0);
    else
    {
        vec3 direction = normalize(v_CubeDirection);
        vec3 color = u_Pass == 0 ? IntegrateDiffuse(direction) : PrefilterSpecular(direction, u_Roughness);
        FragColor = vec4(color, 1.0);
    }
}
