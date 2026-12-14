// 文件职责：供模型与天空共用程序天空取色及指数高度雾计算，输入和输出均在线性 HDR 空间。

uniform bool u_ProceduralSky;
uniform vec3 u_SkyZenith;
uniform vec3 u_SkyHorizon;
uniform vec3 u_SkyGround;
uniform vec3 u_FogColor;
uniform float u_FogDensity;
uniform float u_FogStart;
uniform float u_FogBaseHeight;
uniform float u_FogHeightFalloff;

vec3 SampleSkyGradient(float directionY)
{
    float gradient = sqrt(clamp(abs(directionY), 0.0, 1.0));
    return mix(u_SkyHorizon, directionY >= 0.0 ? u_SkyZenith : u_SkyGround, gradient);
}

vec3 ApproximateSkyIrradiance(float normalY)
{
    return mix(u_SkyGround, mix(u_SkyHorizon, u_SkyZenith, 0.65), normalY * 0.5 + 0.5);
}

vec3 ApplyHeightFog(vec3 color, vec3 eye, vec3 target)
{
    if (u_FogDensity <= 0.0)
        return color;
    float distanceToTarget = length(target - eye);
    float fogLength = distanceToTarget - u_FogStart;
    if (fogLength <= 0.0)
        return color;

    // 跳过 Start Distance 后才开始积分。基准面以下密度恒定，以上按高度指数衰减。
    float startY = mix(eye.y, target.y, u_FogStart / distanceToTarget);
    float low = min(startY, target.y) - u_FogBaseHeight;
    float high = max(startY, target.y) - u_FogBaseHeight;
    float aboveFraction = low >= 0.0 ? 1.0 : (high <= 0.0 ? 0.0 : high / (high - low));
    float lowAbove = max(low, 0.0);
    float span = max(high, 0.0) - lowAbove;
    float x = u_FogHeightFalloff * span;
    // (1-exp(-x))/x 是指数函数在该高度区间的平均值系数。
    // x 接近零时用极限附近的一阶近似，避免相近浮点数相减失去精度。
    float meanAbove = exp(-u_FogHeightFalloff * lowAbove) *
        (x < 0.001 ? 1.0 - 0.5 * x : (1.0 - exp(-x)) / x);
    float opticalDepth = u_FogDensity * fogLength * mix(1.0, meanAbove, aboveFraction);
    float visibility = exp(-opticalDepth);
    return mix(u_FogColor, color, visibility);
}
