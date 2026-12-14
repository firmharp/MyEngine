// 文件职责：定义模型默认材质与实体独立材质覆盖，支持 Phong 和金属度、粗糙度 PBR。
// 保存贴图引用、颜色和反射参数，并校验可序列化覆盖数据的合法性。

#pragma once

#include <MyEngine/Renderer/Texture2D.h>

#include <glm/glm.hpp>

#include <cmath>
#include <memory>
#include <optional>

namespace MyEngine {

    enum class ShadingModel { Phong = 0, PBR = 1 };

    struct Material
    {
        static constexpr float DefaultShininess = 32.0F;
        static constexpr float MaxShininess = 256.0F;

        std::shared_ptr<const Texture2D> DiffuseMap;
        std::shared_ptr<const Texture2D> SpecularMap;
        std::shared_ptr<const Texture2D> NormalMap;
        glm::vec3 DiffuseTint{1.0F};
        float Shininess = DefaultShininess;
        // 旧模型继续默认使用 Phong；PBR 复用 DiffuseMap 作为基础颜色。
        ShadingModel Shading = ShadingModel::Phong;
        float Metallic = 0.0F;
        float Roughness = 0.5F;
    };

    // 每个实体独立保存覆盖值，未设置的槽沿用各子网格的默认材质。
    struct MaterialOverrides
    {
        std::shared_ptr<const Texture2D> DiffuseMap;
        std::shared_ptr<const Texture2D> SpecularMap;
        std::shared_ptr<const Texture2D> NormalMap;
        std::optional<glm::vec3> DiffuseTint;
        std::optional<float> Shininess;
        std::optional<ShadingModel> Shading;
        std::optional<float> Metallic;
        std::optional<float> Roughness;

        [[nodiscard]] bool IsValid() const
        {
            if (Shading && *Shading != ShadingModel::Phong && *Shading != ShadingModel::PBR)
                return false;
            const auto validFactor = [](const std::optional<float>& value) {
                return !value || (std::isfinite(*value) && *value >= 0.0F && *value <= 1.0F);
            };
            if (!validFactor(Metallic) || !validFactor(Roughness))
                return false;
            if ((DiffuseMap && DiffuseMap->SourcePath().empty()) ||
                (SpecularMap && SpecularMap->SourcePath().empty()) ||
                (NormalMap && NormalMap->SourcePath().empty()))
                return false;
            if (DiffuseTint && (!glm::all(glm::greaterThanEqual(*DiffuseTint, glm::vec3(0.0F))) ||
                !glm::all(glm::lessThanEqual(*DiffuseTint, glm::vec3(1.0F)))))
                return false;
            return !Shininess || (std::isfinite(*Shininess) &&
                *Shininess >= 1.0F && *Shininess <= Material::MaxShininess);
        }
    };

} // namespace MyEngine
