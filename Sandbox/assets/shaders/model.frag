// 文件职责：计算 Phong 或 PBR 材质的直接光照、阴影和环境光，输出线性 HDR 颜色及实体拾取编号。
#version 330 core

#include "atmosphere.glsl"

layout(location = 0) out vec4 FragColor;
layout(location = 1) out int PickIndex;
uniform int pickIndex;

in vec3 FragPos;
in float ViewDepth;
in vec3 Normal;
in vec4 WorldTangent;
in vec2 TexCoords;

uniform vec3 cameraPos;
struct Material
{
    sampler2D texture_diffuse1;
    sampler2D texture_specular1;
    vec3 diffuseTint;
    float shininess;
    int shadingModel;
    float metallic;
    float roughness;
};
uniform Material material;

struct DirLight
{
    vec3 direction;
    vec3 diffuse;
    vec3 specular;
    int shadowLayer;
    mat4 lightSpace;
    float minBias;
    float slopeBias;
    int pcfEnabled;
    int pcfQuality;
    float pcfRadius;
    int pcssMode;
    float sourceSize;
    float shadowNear;
    float shadowFar;
    float projectionScale;
    float maxPcssRadius;
    float searchRadius;
};
struct PointLight
{
    vec3 position;
    vec3 radiance;
    float range;
    int shadowLayer;
    float minBias;
    float slopeBias;
    int pcfEnabled;
    int pcfQuality;
    float pcfRadius;
    int pcssMode;
    float sourceSize;
    float shadowNear;
    float shadowFar;
    float projectionScale;
    float maxPcssRadius;
    float searchRadius;
};

struct SpotLight
{
    vec3 position;
    vec3 direction;
    vec3 radiance;
    float range;
    float innerCos;
    float outerCos;
    int shadowLayer;
    mat4 lightSpace;
    float minBias;
    float slopeBias;
    int pcfEnabled;
    int pcfQuality;
    float pcfRadius;
    int pcssMode;
    float sourceSize;
    float shadowNear;
    float shadowFar;
    float projectionScale;
    float maxPcssRadius;
    float searchRadius;
};
uniform int u_SpotCount;
uniform SpotLight u_SpotLights[8];
uniform vec3 u_AmbientLight;
uniform sampler2D u_SSAOMap;
uniform bool u_UseSSAO;
uniform sampler2D u_NormalMap;
uniform bool u_HasNormalMap;
uniform bool u_UseIBL;
uniform samplerCube u_IrradianceMap;
uniform samplerCube u_PrefilterMap;
uniform samplerCube u_ProbeA;
uniform samplerCube u_ProbeB;
uniform vec3 u_ProbeWeights; // 依次为探针 A、探针 B 和全局环境的权重。
uniform float u_ProbeMaxLodA;
uniform float u_ProbeMaxLodB;
uniform sampler2D u_BRDFLUT;
uniform float u_EnvironmentIntensity;
uniform float u_MaxPrefilterLod;
uniform mat4 u_WorldToEnvironment;
uniform int u_DirectionalCount;
uniform int u_PointCount;
uniform DirLight u_DirectionalLights[4];
uniform PointLight u_PointLights[8];

vec3 SRGBToLinear(vec3 value)
{
    return mix(pow((value + 0.055) / 1.055, vec3(2.4)), value / 12.92,
        lessThanEqual(value, vec3(0.04045)));
}

vec3 Phong(vec3 normal, vec3 viewDir, vec3 lightDir, vec3 albedo, vec3 specularMap,
    vec3 diffuseLight, vec3 specularLight)
{
    float diffuse = max(dot(normal, lightDir), 0.0);
    if (diffuse <= 0.0)
        return vec3(0.0);
    vec3 reflected = reflect(-lightDir, normal);
    float highlight = pow(max(dot(viewDir, reflected), 0.0), material.shininess);
    return diffuseLight * diffuse * albedo + specularLight * highlight * specularMap;
}

const float PI = 3.14159265359;

// GGX：粗糙度越小，微表面法线分布越集中。
float DistributionGGX(vec3 N, vec3 H, float roughness)
{
    float alpha = roughness * roughness;
    float NdotH = max(dot(N, H), 0.0);
    // 等价于 1-NoH^2 + NoH^2*alpha^2，使用叉积减少高光中心的精度损失。
    vec3 crossNH = cross(N, H);
    float d = dot(crossNH, crossNH) + NdotH * NdotH * alpha * alpha;
    float k = alpha / max(d, 1e-8);
    return k * k / PI;
}

float GeometrySchlickGGX(float NdotX, float roughness)
{
    float r = roughness + 1.0;
    float k = r * r / 8.0;
    return NdotX / (NdotX * (1.0 - k) + k);
}

vec3 FresnelSchlick(float cosTheta, vec3 F0)
{
    return F0 + (vec3(1.0) - F0) *
        pow(1.0 - clamp(cosTheta, 0.0, 1.0), 5.0);
}

vec3 EvaluatePBR(vec3 N, vec3 V, vec3 L, vec3 baseColor,
    float metallic, float roughness, vec3 radiance)
{
    float NdotL = max(dot(N, L), 0.0);
    float NdotV = max(dot(N, V), 0.0);
    if (NdotL <= 0.0 || NdotV <= 0.0)
        return vec3(0.0);

    vec3 H = normalize(V + L);
    vec3 F0 = mix(vec3(0.04), baseColor, metallic);
    float D = DistributionGGX(N, H, roughness);
    float G = GeometrySchlickGGX(NdotV, roughness) *
        GeometrySchlickGGX(NdotL, roughness);
    vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);
    vec3 specular = D * G * F / max(4.0 * NdotL * NdotV, 0.0001);
    // 金属没有此处的漫反射；非金属按 Fresnel 分配剩余能量。
    vec3 diffuse = (vec3(1.0) - F) * (1.0 - metallic) * baseColor / PI;
    return (diffuse + specular) * radiance * NdotL;
}

uniform sampler2DArray u_ShadowMap;
uniform sampler2DArray u_SpotShadowMap;
uniform sampler2DArray u_PointShadowMap;

// std140 与 CascadeGPUData 一致；独立 UBO 避免占用普通 fragment uniform 容量。
layout(std140) uniform DirectionalCSM
{
    mat4 csmMatrices[16];
    vec4 csmDepth[16];
    vec4 csmBias[16];
    vec4 csmSplits[4];
    vec4 csmSettings[4];
    ivec4 csmInfo[4];
};

// 在 main 的分支之前求世界坐标导数，用于大核内的接收面深度校正。
vec3 receiverDx, receiverDy;
vec2 DiskSample(int i, int count)
{
    if (i == 0) return vec2(0.0);
    float r = sqrt((float(i) - 0.5) / float(count - 1));
    float a = float(i) * 2.39996323;
    return vec2(cos(a), sin(a)) * r;
}
float LinearShadowDepth(float depth, float n, float f, bool perspective)
{
    return perspective ? n * f / max(f - depth * (f - n), 1e-6) : n + depth * (f - n);
}
vec2 ReceiverGradient(mat4 matrix, vec4 clip)
{
    vec4 dx = matrix * vec4(receiverDx, 0.0);
    vec4 dy = matrix * vec4(receiverDy, 0.0);
    vec3 a = (dx.xyz * clip.w - clip.xyz * dx.w) / (clip.w * clip.w) * 0.5;
    vec3 b = (dy.xyz * clip.w - clip.xyz * dy.w) / (clip.w * clip.w) * 0.5;
    float det = a.x * b.y - a.y * b.x;
    if (abs(det) < 1e-10) return vec2(0.0);
    return vec2(b.y * a.z - a.y * b.z, a.x * b.z - b.x * a.z) / det;
}

float CalculateProjectedShadow(sampler2DArray depthMap, int layer, mat4 lightMatrix,
    float minBias, float slopeBias, int pcfEnabled, int pcfQuality, float pcfRadius,
    int pcssMode, float sourceSize, float n, float f, float projectionScale,
    float maxRadius, float searchLimit, bool perspective, vec3 N, vec3 L)
{
    // 世界坐标 -> 光源裁剪坐标 -> NDC -> [0,1] 纹理坐标与深度。
    vec4 clip = lightMatrix * vec4(FragPos, 1.0);
    if (clip.w <= 0.0) return 0.0;
    vec3 p = clip.xyz / clip.w * 0.5 + 0.5;
    if (any(lessThan(p, vec3(0.0))) || any(greaterThan(p, vec3(1.0))))
        return 0.0;
    // 倾斜表面使用更大的偏移，减少表面自遮挡条纹。
    float bias = max(slopeBias * (1.0 - max(dot(N, L), 0.0)), minBias);
    vec2 texel = 1.0 / vec2(textureSize(depthMap, 0).xy);
    if (pcfEnabled == 0 || (pcssMode == 0 && pcfRadius <= 0.0) || (pcssMode == 1 && sourceSize <= 0.0))
        return p.z - bias > texture(depthMap, vec3(p.xy, float(layer))).r ? 1.0 : 0.0;
    if (pcssMode == 1)
    {
        float zr = LinearShadowDepth(p.z, n, f, perspective);
        float searchUV = perspective ? sourceSize * projectionScale * (zr - n) / max(n * zr, 1e-6) :
            sourceSize * max(zr - n, 0.0) * projectionScale;
        searchUV = clamp(searchUV, 0.0, searchLimit * texel.x);
        vec2 gradient = ReceiverGradient(lightMatrix, clip);
        int blockerSamples = pcfQuality == 0 ? 8 : pcfQuality == 1 ? 16 : 32;
        float sum = 0.0;
        int blockers = 0;
        // 中心无遮挡也搜索邻域，才能保留阴影边缘外侧的半影。
        for (int i = 0; i < 32; ++i)
        {
            if (i >= blockerSamples) break;
            vec2 offset = DiskSample(i, blockerSamples) * searchUV;
            vec2 uv = p.xy + offset;
            if (any(lessThan(uv, vec2(0))) || any(greaterThan(uv, vec2(1)))) continue;
            uv = (floor(uv / texel) + 0.5) * texel;
            offset = uv - p.xy;
            float d = texture(depthMap, vec3(uv, float(layer))).r;
            if (d < 1.0 && d < p.z + dot(gradient, offset) - bias)
            {
                sum += LinearShadowDepth(d, n, f, perspective);
                ++blockers;
            }
        }
        if (blockers == 0) return 0.0;
        float zb = sum / float(blockers);
        float gap = max(zr - zb, 0.0);
        float radiusWorld = perspective ? sourceSize * gap / max(zb, n) : sourceSize * gap;
        float radiusUV = radiusWorld * projectionScale / (perspective ? max(zr, n) : 1.0);
        radiusUV = clamp(radiusUV, 0.0, maxRadius * texel.x);
        int samples = pcfQuality == 0 ? 16 : pcfQuality == 1 ? 32 : 64;
        float shadow = 0.0;
        for (int i = 0; i < 64; ++i)
        {
            if (i >= samples) break;
            vec2 offset = DiskSample(i, samples) * radiusUV;
            vec2 uv = p.xy + offset;
            if (any(lessThan(uv, vec2(0))) || any(greaterThan(uv, vec2(1)))) continue;
            uv = (floor(uv / texel) + 0.5) * texel;
            offset = uv - p.xy;
            float d = texture(depthMap, vec3(uv, float(layer))).r;
            shadow += d < 1.0 && p.z + dot(gradient, offset) - bias > d ? 1.0 : 0.0;
        }
        return shadow / float(samples);
    }
    // 质量只改变采样密度，核的覆盖范围由半径独立控制。
    int width = pcfQuality == 0 ? 2 : pcfQuality == 1 ? 3 : 5;
    float shadow = 0.0;
    for (int x = 0; x < 5; ++x)
    {
        if (x >= width) break;
        for (int y = 0; y < 5; ++y)
        {
            if (y >= width) break;
            vec2 offset = (vec2(x, y) / float(width - 1) * 2.0 - 1.0) * pcfRadius * texel;
            float nearestDepth = texture(depthMap, vec3(p.xy + offset, float(layer))).r;
            shadow += p.z - bias > nearestDepth ? 1.0 : 0.0;
        }
    }
    return shadow / float(width * width);
}

int SelectCascade(int lightIndex)
{
    for (int i = 0; i < csmInfo[lightIndex].y; ++i)
        if (ViewDepth <= csmSplits[lightIndex][i]) return i;
    return -1;
}
float SampleCascade(int lightIndex, int level, DirLight light, vec3 N, vec3 L)
{
    int index = lightIndex * 4 + level;
    vec4 depth = csmDepth[index];
    vec4 bias = csmBias[index];
    return CalculateProjectedShadow(u_ShadowMap, csmInfo[lightIndex].x + level, csmMatrices[index],
        bias.x, bias.y, light.pcfEnabled, light.pcfQuality, light.pcfRadius,
        light.pcssMode, light.sourceSize, depth.x, depth.y, depth.z,
        bias.z, light.searchRadius, false, N, L);
}
float CalculateCSM(int lightIndex, DirLight light, vec3 N, vec3 L)
{
    int level = SelectCascade(lightIndex);
    if (level < 0) return 0.0;
    float shadow = SampleCascade(lightIndex, level, light, N, L);
    vec4 settings = csmSettings[lightIndex];
    float start = level == 0 ? settings.x : csmSplits[lightIndex][level - 1];
    float end = csmSplits[lightIndex][level];
    float band = (end - start) * settings.z;
    if (level + 1 < csmInfo[lightIndex].y && band > 0.0 && ViewDepth > end - band)
    {
        float next = SampleCascade(lightIndex, level + 1, light, N, L);
        shadow = mix(shadow, next, smoothstep(end-band, end, ViewDepth));
    }
    if (settings.w > 0.0)
        shadow *= 1.0 - smoothstep(settings.y * (1.0-settings.w), settings.y, ViewDepth);
    return shadow;
}
vec3 CascadeColor(int level)
{
    if (level == 0) return vec3(1,0.3,0.3);
    if (level == 1) return vec3(0.3,1,0.3);
    if (level == 2) return vec3(0.3,0.5,1);
    if (level == 3) return vec3(1,0.8,0.2);
    return vec3(0.5);
}

// OpenGL 3.3 无需立方体数组扩展：将查询方向映射到连续六层二维纹理。
vec3 PointShadowUV(vec3 d, int baseLayer)
{
    vec3 a = abs(d);
    vec2 uv;
    float major;
    int face;
    if (a.x >= a.y && a.x >= a.z)
    {
        major = a.x;
        face = d.x >= 0.0 ? 0 : 1;
        uv = vec2(d.x >= 0.0 ? -d.z : d.z, -d.y);
    }
    else if (a.y >= a.z)
    {
        major = a.y;
        face = d.y >= 0.0 ? 2 : 3;
        uv = vec2(d.x, d.y >= 0.0 ? d.z : -d.z);
    }
    else
    {
        major = a.z;
        face = d.z >= 0.0 ? 4 : 5;
        uv = vec2(d.z >= 0.0 ? d.x : -d.x, -d.y);
    }
    vec2 halfTexel = 0.5 / vec2(textureSize(u_PointShadowMap, 0).xy);
    uv = clamp(uv / max(major, 1e-8) * 0.5 + 0.5, halfTexel, vec2(1.0) - halfTexel);
    return vec3(uv, float(baseLayer + face));
}
// 最近点读取返回纹素中心的径向深度，接收平面距离必须按同一条射线计算。
vec3 PointTexelDirection(vec3 coordinates, int baseLayer)
{
    vec2 size = vec2(textureSize(u_PointShadowMap, 0).xy);
    vec2 st = (floor(coordinates.xy * size) + 0.5) / size * 2.0 - 1.0;
    int face = int(coordinates.z + 0.5) - baseLayer;
    if (face == 0) return normalize(vec3(1, -st.y, -st.x));
    if (face == 1) return normalize(vec3(-1, -st.y, st.x));
    if (face == 2) return normalize(vec3(st.x, 1, st.y));
    if (face == 3) return normalize(vec3(st.x, -1, -st.y));
    if (face == 4) return normalize(vec3(st.x, -st.y, 1));
    return normalize(vec3(-st.x, -st.y, -1));
}
float CalculatePointShadow(PointLight light, vec3 N, vec3 L)
{
    vec3 fromLight = FragPos - light.position;
    float distanceToLight = length(fromLight);
    float currentDepth = distanceToLight / light.range;
    float bias = max(light.minBias, light.slopeBias * (1.0 - max(dot(N, L), 0.0)));
    if (light.pcfEnabled == 0 || (light.pcssMode == 0 && light.pcfRadius <= 0.0) ||
        (light.pcssMode == 1 && light.sourceSize <= 0.0))
        return currentDepth - bias > texture(u_PointShadowMap, PointShadowUV(fromLight, light.shadowLayer)).r ? 1.0 : 0.0;
    if (light.pcssMode == 1)
    {
        vec3 direction = fromLight / max(distanceToLight, 1e-6);
        vec3 up = abs(direction.y) > 0.99 ? vec3(0,0,1) : vec3(0,1,0);
        vec3 right = normalize(cross(direction, up));
        up = cross(right, direction);
        float angularTexel = 2.0 / float(textureSize(u_PointShadowMap, 0).x);
        float search = light.sourceSize * max(distanceToLight - light.shadowNear, 0.0) /
            max(light.shadowNear * distanceToLight, 1e-6);
        search = clamp(search, 0.0, light.searchRadius * angularTexel);
        float plane = dot(N, fromLight);
        int count = light.pcfQuality == 0 ? 8 : light.pcfQuality == 1 ? 16 : 32;
        int blockers = 0;
        float sum = 0.0;
        for (int i = 0; i < 32; ++i)
        {
            if (i >= count) break;
            vec2 disk = DiskSample(i, count) * search;
            vec3 q = normalize(direction + right * disk.x + up * disk.y);
            vec3 coordinates = PointShadowUV(q, light.shadowLayer);
            q = PointTexelDirection(coordinates, light.shadowLayer);
            float denominator = dot(N, q);
            if (abs(denominator) < 1e-5) continue;
            float receiverDistance = plane / denominator;
            if (receiverDistance <= 0.0) continue;
            float d = texture(u_PointShadowMap, coordinates).r;
            if (d < 1.0 && d < receiverDistance / light.range - bias) { sum += d * light.range; ++blockers; }
        }
        if (blockers == 0) return 0.0;
        float zb = sum / float(blockers);
        float radius = light.sourceSize * max(distanceToLight - zb, 0.0) /
            max(zb * distanceToLight, 1e-6);
        radius = clamp(radius, 0.0, light.maxPcssRadius * angularTexel);
        count = light.pcfQuality == 0 ? 16 : light.pcfQuality == 1 ? 32 : 64;
        float shadow = 0.0;
        for (int i = 0; i < 64; ++i)
        {
            if (i >= count) break;
            vec2 disk = DiskSample(i, count) * radius;
            vec3 q = normalize(direction + right * disk.x + up * disk.y);
            vec3 coordinates = PointShadowUV(q, light.shadowLayer);
            q = PointTexelDirection(coordinates, light.shadowLayer);
            float denominator = dot(N, q);
            if (abs(denominator) < 1e-5) continue;
            float receiverDistance = plane / denominator;
            if (receiverDistance <= 0.0) continue;
            float d = texture(u_PointShadowMap, coordinates).r;
            shadow += d < 1.0 && receiverDistance / light.range - bias > d ? 1.0 : 0.0;
        }
        return shadow / float(count);
    }
    float radius = max(distanceToLight, 1.0) * 3.0 * light.pcfRadius / float(textureSize(u_PointShadowMap, 0).x);
    int count = light.pcfQuality == 0 ? 8 : light.pcfQuality == 1 ? 20 : 32;
    float shadow = 0.0;
    // 确定性的 Fibonacci 球面采样，不引入随帧变化的噪声；每次采样重新选面。
    for (int i = 0; i < 32; ++i)
    {
        if (i >= count) break;
        float z = 1.0 - 2.0 * (float(i) + 0.5) / float(count);
        float r = sqrt(max(1.0 - z * z, 0.0));
        float angle = float(i) * 2.39996323;
        vec3 offset = vec3(cos(angle) * r, sin(angle) * r, z);
        shadow += currentDepth - bias > texture(u_PointShadowMap,
            PointShadowUV(fromLight + offset * radius, light.shadowLayer)).r ? 1.0 : 0.0;
    }
    return shadow / float(count);
}

vec3 EvaluateIBL(vec3 N, vec3 V, vec3 albedo, float metallic, float roughness, float ao)
{
    float NoV = clamp(dot(N, V), 0.0, 1.0);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    vec3 F = F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(1.0 - NoV, 5.0);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);

    vec3 diffuse = u_AmbientLight * albedo * ao * (1.0 - metallic);
    vec3 prefiltered = vec3(0.0);
    vec3 R = reflect(-V, N);
    if (u_UseIBL)
    {
        vec3 irradiance;
        if (u_ProceduralSky)
        {
            // 粗糙表面反射向天空平均色过渡，太阳继续通过方向光计算。
            irradiance = ApproximateSkyIrradiance(N.y);
            vec3 average = (u_SkyZenith + 2.0 * u_SkyHorizon + u_SkyGround) * 0.25;
            prefiltered = mix(SampleSkyGradient(R.y), average, roughness * roughness);
        }
        else
        {
            mat3 worldToEnvironment = mat3(u_WorldToEnvironment);
            irradiance = texture(u_IrradianceMap, worldToEnvironment * N).rgb;
            prefiltered = textureLod(u_PrefilterMap, worldToEnvironment * R, roughness * u_MaxPrefilterLod).rgb;
        }
        diffuse = kD * irradiance * albedo * ao * u_EnvironmentIntensity;
        prefiltered *= u_EnvironmentIntensity;
    }
    // 局部图已记录场景的 HDR 亮度，在 BRDF 计算前与全局项混合。
    prefiltered *= u_ProbeWeights.z;
    if (u_ProbeWeights.x > 0.0)
        prefiltered += u_ProbeWeights.x * textureLod(u_ProbeA, R, roughness * u_ProbeMaxLodA).rgb;
    if (u_ProbeWeights.y > 0.0)
        prefiltered += u_ProbeWeights.y * textureLod(u_ProbeB, R, roughness * u_ProbeMaxLodB).rgb;
    vec2 brdf = texture(u_BRDFLUT, vec2(NoV, roughness)).rg;
    vec3 specular = prefiltered * (F0 * brdf.x + brdf.y);
    return diffuse + specular;
}

vec3 ResolveShadingNormal(vec3 N)
{
    // 法线图保存线性方向分量，RGB 从 [0, 1] 解码到 [-1, 1]。
    vec3 localNormal = texture(u_NormalMap, TexCoords).rgb * 2.0 - 1.0;
    vec3 T = WorldTangent.xyz - N * dot(N, WorldTangent.xyz);
    float tangentLength2 = dot(T, T);
    if (abs(WorldTangent.w) < 0.999 || !(tangentLength2 > 1e-10))
        return N;

    T *= inversesqrt(tangentLength2);
    vec3 B = cross(N, T) * sign(WorldTangent.w);
    vec3 mapped = mat3(T, B, N) * localNormal;
    float mappedLength2 = dot(mapped, mapped);
    return mappedLength2 > 1e-10 ? mapped * inversesqrt(mappedLength2) : N;
}

void main()
{
    receiverDx = dFdx(FragPos);
    receiverDy = dFdy(FragPos);
    vec3 normal = normalize(Normal);
    vec3 toCamera = cameraPos - FragPos;
    vec3 viewDir = toCamera / max(length(toCamera), 0.0001);
    // Decode color textures. Specular maps contain linear intensity data.
    vec3 albedo = SRGBToLinear(texture(material.texture_diffuse1, TexCoords).rgb) * material.diffuseTint;
    vec3 specularMap = texture(material.texture_specular1, TexCoords).rgb;
    bool usePBR = material.shadingModel == 1;
    // 贴图法线用于着色，几何法线仍用于阴影接收偏移。
    vec3 shadingNormal = usePBR && u_HasNormalMap ? ResolveShadingNormal(normal) : normal;
    float metallic = clamp(material.metallic, 0.0, 1.0);
    float roughness = clamp(material.roughness, 0.045, 1.0);
    // 镜面抗锯齿：法线在相邻像素间变化越快，高光需要覆盖的角度范围就越大。
    // usePBR 来自同一次绘制共用的材质参数，分支在相邻片元间一致。
    if (usePBR)
    {
        vec3 normalDx = dFdx(shadingNormal);
        vec3 normalDy = dFdy(shadingNormal);
        float variance = 0.15 * (dot(normalDx, normalDx) + dot(normalDy, normalDy));

        // GGX 使用 alpha = roughness²，累加方差后换算回 PBR 和 IBL 共用的粗糙度。
        float alpha = roughness * roughness;
        float filteredAlphaSquared = min(1.0, alpha * alpha + min(2.0 * variance, 0.2));
        roughness = sqrt(sqrt(filteredAlphaSquared));
    }
    // AO 与场景同尺寸，按像素对齐。仅衰减环境漫反射。
    float ao = u_UseSSAO ? texelFetch(u_SSAOMap, ivec2(gl_FragCoord.xy), 0).r : 1.0;
    vec3 result = u_AmbientLight * albedo * ao;
    if (u_UseIBL && u_ProceduralSky && !usePBR)
        result = ApproximateSkyIrradiance(normal.y) * albedo * ao * u_EnvironmentIntensity;
    if (usePBR)
        result = (u_UseIBL || u_ProbeWeights.x > 0.0 || u_ProbeWeights.y > 0.0)
            ? EvaluateIBL(shadingNormal, viewDir, albedo, metallic, roughness, ao)
            : result * (1.0 - metallic);
    for (int i = 0; i < u_DirectionalCount; ++i)
    {
        DirLight light = u_DirectionalLights[i];
        vec3 L = normalize(-light.direction);
        vec3 directLighting;
        if (usePBR)
            directLighting = EvaluatePBR(shadingNormal, viewDir, L, albedo,
                metallic, roughness, light.diffuse);
        else
            directLighting = Phong(normal, viewDir, L, albedo, specularMap,
                light.diffuse, light.specular);
        float shadow = 0.0;
        if (csmInfo[i].y > 0) shadow = CalculateCSM(i, light, normal, L);
        else if (light.shadowLayer >= 0)
            shadow = CalculateProjectedShadow(u_ShadowMap, light.shadowLayer, light.lightSpace,
                light.minBias, light.slopeBias, light.pcfEnabled, light.pcfQuality, light.pcfRadius,
                light.pcssMode, light.sourceSize, light.shadowNear, light.shadowFar, light.projectionScale,
                light.maxPcssRadius, light.searchRadius, false, normal, L);
        result += (1.0 - shadow) * directLighting;
    }
    for (int i = 0; i < u_PointCount; ++i)
    {
        PointLight light = u_PointLights[i];
        vec3 toLight = light.position - FragPos;
        float distanceToLight = length(toLight);
        if (distanceToLight >= light.range || distanceToLight < 0.0001)
            continue;
        float falloff = 1.0 - distanceToLight / light.range;
        vec3 radiance = light.radiance * falloff * falloff;
        vec3 L = toLight / distanceToLight;
        vec3 directLighting = usePBR ? EvaluatePBR(shadingNormal, viewDir, L, albedo,
            metallic, roughness, radiance) : Phong(normal, viewDir, L, albedo, specularMap, radiance, radiance);
        float shadow = light.shadowLayer >= 0 ? CalculatePointShadow(light, normal, L) : 0.0;
        result += (1.0 - shadow) * directLighting;
    }
    for (int i = 0; i < u_SpotCount; ++i)
    {
        SpotLight light = u_SpotLights[i];
        vec3 toLight = light.position - FragPos;
        float distanceToLight = length(toLight);
        if (distanceToLight >= light.range || distanceToLight < 0.0001) continue;
        vec3 L = toLight / distanceToLight;
        float cone = smoothstep(light.outerCos, light.innerCos, dot(-L, normalize(light.direction)));
        if (cone <= 0.0) continue;
        float falloff = 1.0 - distanceToLight / light.range;
        vec3 radiance = light.radiance * falloff * falloff * cone;
        vec3 directLighting = usePBR ? EvaluatePBR(shadingNormal, viewDir, L, albedo,
            metallic, roughness, radiance) : Phong(normal, viewDir, L, albedo, specularMap, radiance, radiance);
        float shadow = light.shadowLayer >= 0 ? CalculateProjectedShadow(u_SpotShadowMap, light.shadowLayer,
            light.lightSpace, light.minBias, light.slopeBias, light.pcfEnabled, light.pcfQuality, light.pcfRadius,
            light.pcssMode, light.sourceSize, light.shadowNear, light.shadowFar, light.projectionScale,
            light.maxPcssRadius, light.searchRadius, true, normal, L) : 0.0;
        result += (1.0 - shadow) * directLighting;
    }
    for (int i = 0; i < u_DirectionalCount; ++i)
        if (csmInfo[i].y > 0 && csmInfo[i].z != 0)
        {
            result = mix(result, CascadeColor(SelectCascade(i)), 0.55);
            break;
        }
    FragColor = vec4(ApplyHeightFog(result, cameraPos, FragPos), 1.0);
    PickIndex = pickIndex;
}
