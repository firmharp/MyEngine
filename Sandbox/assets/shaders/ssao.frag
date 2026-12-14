// 文件职责：在观察空间重建表面，在法线半球内采样并估算环境光可见性。
#version 330 core

layout(location = 0) out vec4 FragColor;
uniform sampler2D u_Depth;
uniform sampler2D u_Normals;
uniform mat4 u_Projection;
uniform mat4 u_InverseProjection;
uniform float u_Radius;
uniform float u_Bias;
uniform float u_Strength;

const int SampleCount = 32;
uniform vec3 u_Samples[SampleCount];

vec3 ReconstructViewPosition(ivec2 pixel, ivec2 size, float depth)
{
    vec2 uv = (vec2(pixel) + 0.5) / vec2(size);
    vec4 ndc = vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    vec4 view = u_InverseProjection * ndc;
    return view.xyz / view.w;
}

mat3 SamplingBasis(vec3 N, ivec2 pixel)
{
    vec3 up = abs(N.z) < 0.99 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(up, N));
    vec3 B = cross(N, T);
    // 固定的逐像素旋转避免重复的采样方向形成规则条纹。
    float noise = fract(52.9829189 * fract(dot(vec2(pixel), vec2(0.06711056, 0.00583715))));
    float angle = 6.28318530718 * noise;
    vec3 rotatedT = cos(angle) * T + sin(angle) * B;
    return mat3(rotatedT, cross(N, rotatedT), N);
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    ivec2 size = textureSize(u_Depth, 0);
    float depth = texelFetch(u_Depth, pixel, 0).r;
    vec3 normal = texelFetch(u_Normals, pixel, 0).xyz;
    float normalLength2 = dot(normal, normal);
    if (depth >= 1.0 || !(normalLength2 > 1e-10))
    {
        FragColor = vec4(1.0);
        return;
    }

    vec3 P = ReconstructViewPosition(pixel, size, depth);
    vec3 N = normal * inversesqrt(normalLength2);
    mat3 basis = SamplingBasis(N, pixel);
    float occlusion = 0.0;
    for (int i = 0; i < SampleCount; ++i)
    {
        vec3 Q = P + basis * u_Samples[i] * u_Radius;
        vec4 clip = u_Projection * vec4(Q, 1.0);
        if (clip.w <= 0.0)
            continue;
        vec3 ndc = clip.xyz / clip.w;
        if (any(greaterThanEqual(abs(ndc), vec3(1.0))))
            continue;

        ivec2 samplePixel = min(ivec2((ndc.xy * 0.5 + 0.5) * vec2(size)), size - 1);
        float sampleDepth = texelFetch(u_Depth, samplePixel, 0).r;
        if (sampleDepth >= 1.0)
            continue;

        vec3 S = ReconstructViewPosition(samplePixel, size, sampleDepth);
        vec3 delta = S - P;
        // 观察空间中 Z 越大越靠近相机。再排除共面误差和超出三维半径的表面。
        if (S.z <= Q.z + u_Bias || dot(delta, N) <= u_Bias)
            continue;
        float distanceToSurface = length(delta);
        if (distanceToSurface < u_Radius)
            occlusion += 1.0 - smoothstep(0.0, u_Radius, distanceToSurface);
    }

    // 屏幕外和无有效深度的样本不给遮蔽贡献。
    float ao = 1.0 - clamp(occlusion * (u_Strength / float(SampleCount)), 0.0, 1.0);
    FragColor = vec4(vec3(ao), 1.0);
}
