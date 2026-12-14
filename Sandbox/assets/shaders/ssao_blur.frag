// 文件职责：按屏幕距离和观察空间深度差平滑 AO，减少噪点并保留几何边缘。
#version 330 core

layout(location = 0) out vec4 FragColor;
uniform sampler2D u_Depth;
uniform sampler2D u_RawAO;
uniform mat4 u_InverseProjection;
uniform float u_DepthSigma;

float ViewZ(ivec2 pixel, ivec2 size, float depth)
{
    vec2 uv = (vec2(pixel) + 0.5) / vec2(size);
    vec4 view = u_InverseProjection * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    return view.z / view.w;
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    ivec2 size = textureSize(u_Depth, 0);
    float depth = texelFetch(u_Depth, pixel, 0).r;
    if (depth >= 1.0)
    {
        FragColor = vec4(1.0);
        return;
    }

    float centerZ = ViewZ(pixel, size, depth);
    float sum = 0.0;
    float weights = 0.0;
    for (int y = -2; y <= 2; ++y)
    {
        for (int x = -2; x <= 2; ++x)
        {
            ivec2 p = pixel + ivec2(x, y);
            if (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, size)))
                continue;
            float nearbyDepth = texelFetch(u_Depth, p, 0).r;
            if (nearbyDepth >= 1.0)
                continue;

            float depthDelta = (ViewZ(p, size, nearbyDepth) - centerZ) / u_DepthSigma;
            float weight = exp(-0.25 * float(x * x + y * y) - 0.5 * depthDelta * depthDelta);
            sum += texelFetch(u_RawAO, p, 0).r * weight;
            weights += weight;
        }
    }

    FragColor = vec4(vec3(sum / max(weights, 1e-6)), 1.0);
}
