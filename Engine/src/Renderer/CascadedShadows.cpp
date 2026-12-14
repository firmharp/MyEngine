// 文件职责：根据相机投影恢复视锥，计算四级方向光阴影分界、包围球覆盖与纹素对齐。
// 将相关投射物包围盒纳入深度范围，并生成各级矩阵、PCSS 换算尺度及纹素尺度 Bias。

#include <MyEngine/Renderer/CascadedShadows.h>
#include <MyEngine/Renderer/Model.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace MyEngine {
    DirectionalCascades BuildDirectionalCascades(const RenderSnapshot& snapshot,
        const DirectionalLightData& light, int resolution)
    {
        DirectionalCascades result;
        const auto& camera = snapshot.Camera();
        const auto& settings = light.Shadows;
        if (!settings.IsValid() || resolution <= 512 || glm::length(light.Direction) < 0.0001F)
            throw std::invalid_argument("Invalid CSM input");
        const auto inverseProjection = glm::inverse(camera.Projection);
        const auto nearPoint = inverseProjection * glm::vec4(0,0,-1,1);
        const auto farPoint = inverseProjection * glm::vec4(0,0,1,1);
        const float cameraNear = -nearPoint.z / nearPoint.w;
        const float cameraFar = -farPoint.z / farPoint.w;
        const float shadowFar = std::min(cameraFar, settings.ShadowDistance);
        if (!std::isfinite(cameraNear) || !std::isfinite(cameraFar) || cameraNear <= 0 || cameraFar <= cameraNear)
            throw std::invalid_argument("CSM requires finite camera clipping planes");
        if (shadowFar <= cameraNear + 0.001F) return result;
        result.CameraNear = cameraNear;
        result.ShadowFar = shadowFar;
        result.Count = 4;
        for (int i = 0; i < 4; ++i)
        {
            const float fraction = (i + 1) / 4.0F;
            const float logarithmic = cameraNear * std::pow(shadowFar / cameraNear, fraction);
            const float uniform = cameraNear + (shadowFar - cameraNear) * fraction;
            result.Splits[i] = glm::mix(uniform, logarithmic, settings.SplitLambda);
        }
        const auto inverseVP = glm::inverse(camera.Projection * camera.View);
        glm::vec3 fullNear[4], fullFar[4];
        for (int i = 0; i < 4; ++i)
        {
            const float x = (i & 1) ? 1.0F : -1.0F;
            const float y = (i & 2) ? 1.0F : -1.0F;
            auto n = inverseVP * glm::vec4(x,y,-1,1);
            auto f = inverseVP * glm::vec4(x,y,1,1);
            fullNear[i] = glm::vec3(n / n.w);
            fullFar[i] = glm::vec3(f / f.w);
        }
        const auto direction = glm::normalize(light.Direction);
        const auto up = std::abs(direction.y) > 0.99F ? glm::vec3(0,0,1) : glm::vec3(0,1,0);
        // 固定的光源旋转坐标系：对世界锚点对齐，不对随相机移动的局部零点取整。
        const auto orientation = glm::lookAt(glm::vec3(0), direction, up);
        struct Bounds { glm::vec3 Min, Max; };
        std::vector<Bounds> casters;
        for (const auto& item : snapshot.Items())
        {
            Bounds bounds{glm::vec3(std::numeric_limits<float>::max()), glm::vec3(std::numeric_limits<float>::lowest())};
            const auto matrix = orientation * item.WorldTransform;
            const auto& low = item.Pose ? item.Pose->Bounds.Min : item.Asset->BoundsMin();
            const auto& high = item.Pose ? item.Pose->Bounds.Max : item.Asset->BoundsMax();
            for (int i = 0; i < 8; ++i)
            {
                const auto p = glm::vec3(matrix * glm::vec4((i&1)?high.x:low.x,
                    (i&2)?high.y:low.y, (i&4)?high.z:low.z, 1));
                bounds.Min = glm::min(bounds.Min, p);
                bounds.Max = glm::max(bounds.Max, p);
            }
            casters.push_back(bounds);
        }
        for (int level = 0; level < 4; ++level)
        {
            float start = level ? result.Splits[level-1] : cameraNear;
            const float end = result.Splits[level];
            // 下一层提前覆盖上一层末尾的混合带。
            if (level) start -= (start - (level > 1 ? result.Splits[level-2] : cameraNear)) * settings.CascadeBlendRatio;
            glm::vec3 corners[8], center(0);
            for (int i = 0; i < 4; ++i)
            {
                corners[i] = glm::mix(fullNear[i], fullFar[i], (start-cameraNear)/(cameraFar-cameraNear));
                corners[i+4] = glm::mix(fullNear[i], fullFar[i], (end-cameraNear)/(cameraFar-cameraNear));
                center += corners[i] + corners[i+4];
            }
            center /= 8.0F;
            float radius = 0;
            for (const auto& p : corners) radius = std::max(radius, glm::length(p-center));
            radius = std::ceil(radius * 16) / 16;
            const auto& filter = settings.Filter;
            const bool pcss = filter.Enabled && filter.Mode == ShadowFilterMode::PCSS;
            const float padding = filter.Enabled ? (pcss ? filter.SearchRadius : filter.Radius) : 0;
            const float extent = (radius + (pcss ? settings.MaxSoftnessWorld : 0)) /
                (1 - 2 * (padding + 2) / resolution);
            const float texel = 2 * extent / resolution;
            auto lightCenter = glm::vec3(orientation * glm::vec4(center,1));
            lightCenter.x = std::round(lightCenter.x / texel) * texel;
            lightCenter.y = std::round(lightCenter.y / texel) * texel;
            float minZ = std::numeric_limits<float>::max(), maxZ = std::numeric_limits<float>::lowest();
            for (const auto& p : corners)
            {
                const float z = (orientation * glm::vec4(p,1)).z;
                minZ = std::min(minZ,z); maxZ = std::max(maxZ,z);
            }
            for (const auto& b : casters)
            {
                if (b.Max.x < lightCenter.x-extent || b.Min.x > lightCenter.x+extent ||
                    b.Max.y < lightCenter.y-extent || b.Min.y > lightCenter.y+extent) continue;
                minZ = std::min(minZ,b.Min.z); maxZ = std::max(maxZ,b.Max.z);
            }
            auto& cascade = result.Cascades[level];
            const float eyeZ = maxZ + settings.DepthPadding + 0.1F;
            cascade.Near = 0.1F;
            cascade.Far = std::max(0.2F, eyeZ - minZ + settings.DepthPadding);
            cascade.Extent = extent;
            cascade.WorldTexel = texel;
            const float depthRange = cascade.Far - cascade.Near;
            cascade.MinBias = settings.TexelBias * texel / depthRange;
            cascade.SlopeBias = settings.SlopeTexelBias * texel / depthRange;
            const auto view = glm::translate(glm::mat4(1), -glm::vec3(lightCenter.x,lightCenter.y,eyeZ)) * orientation;
            cascade.Matrix = glm::ortho(-extent,extent,-extent,extent,cascade.Near,cascade.Far) * view;
        }
        return result;
    }
}
