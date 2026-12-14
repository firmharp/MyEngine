// 文件职责：实现带版本兼容的场景文本保存与加载，覆盖模型、材质、相机、动画、脚本、物理、地形和阴影设置。
// 校验读取数据、恢复共享资源引用，并通过临时文件完成保存和失败清理。

#include <MyEngine/Scene/SceneSerializer.h>
#include <MyEngine/Renderer/Model.h>

#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace MyEngine {
namespace {

constexpr int SceneVersion = 23;
constexpr std::size_t MaxSceneEntities = 100000;

std::runtime_error InvalidAnimator(const std::string& entityName, const AnimatorComponent& animator)
{
    return std::runtime_error("Invalid Animator on entity '" + entityName + "' for clip '" + animator.ClipName +
        "': requires a playable clip and a finite positive speed; Player Start needs a ground state machine.");
}

std::runtime_error InvalidStateMachine(const std::string& entityName, const std::string& reason)
{
    return std::runtime_error("Invalid animation state machine on entity '" + entityName + "': " + reason);
}

void WriteStateMachine(std::ostream& file, const AnimationStateMachineDefinition& machine)
{
    file << ' ' << machine.InitialState << ' ' << machine.States.size() << ' ' << machine.Parameters.size()
         << ' ' << machine.Transitions.size();
    for (const auto& state : machine.States)
        file << ' ' << state.ID << ' ' << std::quoted(state.Name) << ' ' << std::quoted(state.ClipName)
             << ' ' << (state.Loop ? 1 : 0) << ' ' << state.PlaybackSpeed;
    for (const auto& parameter : machine.Parameters)
        file << ' ' << std::quoted(parameter.Name) << ' ' << parameter.DefaultValue;
    for (const auto& rule : machine.Transitions)
        file << ' ' << rule.From << ' ' << rule.To << ' ' << static_cast<int>(rule.Condition)
             << ' ' << std::quoted(rule.Parameter) << ' ' << rule.Threshold << ' ' << rule.BlendSeconds;
}

AnimationStateMachineDefinition ReadStateMachine(std::istream& file, const std::string& entityName)
{
    AnimationStateMachineDefinition machine;
    std::size_t states = 0, parameters = 0, transitions = 0;
    if (!(file >> machine.InitialState >> states >> parameters >> transitions) ||
        states == 0 || states > machine.MaxStates || parameters > machine.MaxParameters ||
        transitions > machine.MaxTransitions)
        throw InvalidStateMachine(entityName, "invalid state machine header or counts.");
    machine.States.resize(states);
    machine.Parameters.resize(parameters);
    machine.Transitions.resize(transitions);
    for (auto& state : machine.States)
    {
        int loop = 0;
        if (!(file >> state.ID >> std::quoted(state.Name) >> std::quoted(state.ClipName) >> loop >>
                state.PlaybackSpeed) || (loop != 0 && loop != 1))
            throw InvalidStateMachine(entityName, "invalid state record.");
        state.Loop = loop == 1;
    }
    for (auto& parameter : machine.Parameters)
        if (!(file >> std::quoted(parameter.Name) >> parameter.DefaultValue))
            throw InvalidStateMachine(entityName, "invalid float parameter record.");
    for (auto& rule : machine.Transitions)
    {
        int condition = 0;
        if (!(file >> rule.From >> rule.To >> condition >> std::quoted(rule.Parameter) >> rule.Threshold >>
                rule.BlendSeconds) || condition < 0 || condition > static_cast<int>(AnimationCondition::Less))
            throw InvalidStateMachine(entityName, "invalid transition record.");
        rule.Condition = static_cast<AnimationCondition>(condition);
    }
    return machine;
}

void ValidateEnvironment(const SceneEnvironment& environment)
{
    if (!std::isfinite(environment.Intensity) || environment.Intensity < 0.0F ||
        !std::isfinite(environment.RotationDegrees) ||
        (environment.Enabled && environment.SourcePath.empty()))
        throw std::runtime_error("Invalid scene environment");

    const auto& fog = environment.Fog;
    if (!glm::all(glm::greaterThanEqual(fog.Color, glm::vec3(0.0F))) ||
        !glm::all(glm::lessThanEqual(fog.Color, glm::vec3(1.0F))) ||
        !std::isfinite(fog.Density) || fog.Density < 0.0F ||
        !std::isfinite(fog.StartDistance) || fog.StartDistance < 0.0F ||
        !std::isfinite(fog.BaseHeight) ||
        !std::isfinite(fog.HeightFalloff) || fog.HeightFalloff < 0.0F)
        throw std::runtime_error("Invalid scene fog settings");
}

bool IsFinite(const glm::vec3& value)
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

void ValidateTransform(const TransformComponent& transform)
{
    if (!IsFinite(transform.Position) ||
        !IsFinite(transform.RotationDegrees) ||
        !IsFinite(transform.Scale) ||
        transform.Scale.x == 0.0F ||
        transform.Scale.y == 0.0F ||
        transform.Scale.z == 0.0F)
    {
        throw std::runtime_error("Invalid entity transform");
    }
}

void WriteMaterialOverrides(std::ostream& file, const MaterialOverrides& overrides)
{
    if (!overrides.IsValid())
        throw std::runtime_error("Invalid material overrides");

    const auto writeMap = [&](const std::shared_ptr<const Texture2D>& map) {
        const auto path = map ? map->SourcePath().generic_u8string() : std::u8string{};
        file << ' ' << std::quoted(std::string(path.begin(), path.end()));
    };
    writeMap(overrides.DiffuseMap);
    writeMap(overrides.SpecularMap);
    file << ' ' << (overrides.DiffuseTint ? 1 : 0);
    if (overrides.DiffuseTint)
    {
        const auto& tint = *overrides.DiffuseTint;
        file << ' ' << tint.r << ' ' << tint.g << ' ' << tint.b;
    }
    file << ' ' << (overrides.Shininess ? 1 : 0);
    if (overrides.Shininess)
        file << ' ' << *overrides.Shininess;
    // v9：只保存覆盖值；未覆盖的参数继续使用模型默认材质。
    file << ' ' << (overrides.Shading ? 1 : 0);
    if (overrides.Shading)
        file << ' ' << static_cast<int>(*overrides.Shading);
    file << ' ' << (overrides.Metallic ? 1 : 0);
    if (overrides.Metallic)
        file << ' ' << *overrides.Metallic;
    file << ' ' << (overrides.Roughness ? 1 : 0);
    if (overrides.Roughness)
        file << ' ' << *overrides.Roughness;
    // v16：追加独立的法线贴图路径。
    writeMap(overrides.NormalMap);
}

using TextureCache = std::unordered_map<std::filesystem::path, std::shared_ptr<const Texture2D>>;

MaterialOverrides ReadMaterialOverrides(std::istream& file, bool hasModel, TextureCache& textures, int version)
{
    MaterialOverrides overrides;
    std::string diffuse, specular, normal;
    int hasTint = 0;
    int hasShininess = 0;
    if (!(file >> std::quoted(diffuse) >> std::quoted(specular) >> hasTint) ||
        (hasTint != 0 && hasTint != 1))
        throw std::runtime_error("Invalid material override record");
    if (hasTint)
    {
        auto& tint = overrides.DiffuseTint.emplace(1.0F);
        if (!(file >> tint.r >> tint.g >> tint.b))
            throw std::runtime_error("Invalid material tint");
    }
    if (!(file >> hasShininess) || (hasShininess != 0 && hasShininess != 1))
        throw std::runtime_error("Invalid material shininess flag");
    if (hasShininess && !(file >> overrides.Shininess.emplace()))
        throw std::runtime_error("Invalid material shininess");

    if (version >= 9)
    {
        const auto readFlag = [&]() {
            int flag = 0;
            if (!(file >> flag) || (flag != 0 && flag != 1))
                throw std::runtime_error("Invalid PBR material flag");
            return flag != 0;
        };
        if (readFlag())
        {
            int shading = 0;
            if (!(file >> shading) || (shading != 0 && shading != 1))
                throw std::runtime_error("Invalid shading model");
            overrides.Shading = static_cast<ShadingModel>(shading);
        }
        if (readFlag() && !(file >> overrides.Metallic.emplace()))
            throw std::runtime_error("Invalid metallic factor");
        if (readFlag() && !(file >> overrides.Roughness.emplace()))
            throw std::runtime_error("Invalid roughness factor");
    }
    if (version >= 16 && !(file >> std::quoted(normal)))
        throw std::runtime_error("Invalid normal map path");
    if (!overrides.IsValid() || (!hasModel && (!diffuse.empty() || !specular.empty() || !normal.empty() || hasTint ||
        hasShininess || overrides.Shading || overrides.Metallic || overrides.Roughness)))
        throw std::runtime_error("Invalid material overrides");

    const auto loadMap = [&](const std::string& path) -> std::shared_ptr<const Texture2D> {
        if (path.empty())
            return nullptr;
        const auto source = std::filesystem::path(std::u8string(path.begin(), path.end())).lexically_normal();
        auto existing = textures.find(source);
        if (existing == textures.end())
            existing = textures.emplace(source, std::make_shared<Texture2D>(source)).first;
        return existing->second;
    };
    overrides.DiffuseMap = loadMap(diffuse);
    overrides.SpecularMap = loadMap(specular);
    overrides.NormalMap = loadMap(normal);
    return overrides;
}

} // namespace

void SceneSerializer::Save(const Scene& scene, const std::filesystem::path& path)
{
    if (scene.Entities().size() > MaxSceneEntities)
        throw std::runtime_error("Scene contains too many entities");

    auto temporaryPath = path;
    temporaryPath += ".tmp";

    try
    {
        std::ofstream file;
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.imbue(std::locale::classic());
        file.open(temporaryPath, std::ios::out | std::ios::trunc);

        file << "MYENGINE_SCENE " << SceneVersion << '\n'
             << scene.Entities().size() << '\n'
             << std::setprecision(std::numeric_limits<float>::max_digits10);

        const auto& environment = scene.Environment();
        ValidateEnvironment(environment);
        const auto hdrPath = environment.SourcePath.generic_u8string();
        file << "Environment " << std::quoted(std::string(hdrPath.begin(), hdrPath.end()))
             << ' ' << static_cast<int>(environment.Enabled) << ' ' << environment.Intensity
             << ' ' << environment.RotationDegrees << ' ' << static_cast<int>(environment.ShowSkybox) << '\n';
        const auto& fog = environment.Fog;
        file << "Atmosphere " << static_cast<int>(environment.UseProceduralSky) << ' '
             << static_cast<int>(fog.Enabled) << ' ' << static_cast<int>(fog.MatchProceduralSky) << ' '
             << fog.Color.x << ' ' << fog.Color.y << ' ' << fog.Color.z << ' '
             << fog.Density << ' ' << fog.StartDistance << ' ' << fog.BaseHeight << ' '
             << fog.HeightFalloff << '\n';

        const auto* primary = scene.PrimaryCamera();
        const auto* playerSpawn = scene.PlayerSpawn();
        for (const Entity& entity : scene.Entities())
        {
            const auto& transform = entity.Transform;
            ValidateTransform(transform);

            const auto& asset = entity.RenderModel.Asset;
            if (asset && asset->SourcePath().empty() && !entity.Terrain)
                throw std::runtime_error("Generated model has no terrain source to save");
            const auto source = asset ? asset->SourcePath().generic_u8string() : std::u8string{};
            const std::string modelPath(source.begin(), source.end());

            file << "entity " << std::quoted(entity.Name) << ' '
                 << transform.Position.x << ' '
                 << transform.Position.y << ' '
                 << transform.Position.z << ' '
                 << transform.RotationDegrees.x << ' '
                 << transform.RotationDegrees.y << ' '
                 << transform.RotationDegrees.z << ' '
                 << transform.Scale.x << ' '
                 << transform.Scale.y << ' '
                 << transform.Scale.z << ' '
                 << std::quoted(modelPath) << ' ' << (entity.Camera ? 1 : 0);

            if (entity.Camera)
            {
                const auto& camera = *entity.Camera;
                if (!camera.IsValid())
                    throw std::runtime_error("Invalid camera settings");

                file << ' ' << (&entity == primary ? 1 : 0)
                     << ' ' << camera.FovDegrees
                     << ' ' << camera.NearClip
                     << ' ' << camera.FarClip;
            }
            file << ' ' << (entity.NativeScript ? 1 : 0);
            if (entity.NativeScript)
            {
                const auto& script = *entity.NativeScript;
                if (!script.IsValid())
                    throw std::runtime_error("Invalid native script settings");

                file << " Rotate " << script.DegreesPerSecond;
            }
            file << ' ' << (entity.BoxPhysics ? 1 : 0);
            if (entity.BoxPhysics)
            {
                const auto& physics = *entity.BoxPhysics;
                if (!physics.IsValid())
                    throw std::runtime_error("Invalid box physics settings");

                const auto& half = physics.Collider.HalfExtents;
                const auto& offset = physics.Collider.Offset;
                file << ' ' << (physics.Body.Type == RigidBodyType::Dynamic ? 1 : 0)
                     << ' ' << physics.Body.Friction << ' ' << physics.Body.Restitution
                     << ' ' << half.x << ' ' << half.y << ' ' << half.z
                     << ' ' << offset.x << ' ' << offset.y << ' ' << offset.z
                     << ' ' << physics.Body.MassKg;
            }
            // v7 将地形来源写在材质覆盖前，加载时据此判断实体是否有可绘制资源。
            file << ' ' << (entity.Terrain ? 1 : 0);
            if (entity.Terrain)
            {
                const auto& terrain = entity.Terrain->Settings;
                if (!terrain.IsValid() || !asset || !modelPath.empty() || entity.BoxPhysics)
                    throw std::runtime_error("Invalid terrain settings");
                const auto heightmap = terrain.Heightmap.generic_u8string();
                file << ' ' << std::quoted(std::string(heightmap.begin(), heightmap.end()))
                     << ' ' << terrain.CellSize << ' ' << terrain.HeightScale << ' ' << terrain.MetersPerTile
                     << ' ' << (terrain.EnableCollision ? 1 : 0);
            }
            const auto& overrides = entity.RenderModel.Overrides;
            if (!asset && (overrides.DiffuseMap || overrides.SpecularMap || overrides.NormalMap ||
                overrides.DiffuseTint || overrides.Shininess ||
                overrides.Shading || overrides.Metallic || overrides.Roughness))
                throw std::runtime_error("Material overrides require a model");
            WriteMaterialOverrides(file, overrides);
            file << ' ' << (entity.Light ? 1 : 0);
            if (entity.Light)
            {
                const auto& light = *entity.Light;
                if (!light.IsValid())
                    throw std::runtime_error("Invalid light settings");
                file << ' ' << static_cast<int>(light.Type)
                     << ' ' << (light.Enabled ? 1 : 0)
                     << ' ' << light.Color.r << ' ' << light.Color.g << ' ' << light.Color.b
                     << ' ' << light.Intensity << ' ' << light.Range;
                const auto& shadow = light.Shadows;
                file << ' ' << (shadow.Enabled ? 1 : 0)
                     << ' ' << shadow.Center.x << ' ' << shadow.Center.y << ' ' << shadow.Center.z
                     << ' ' << shadow.HalfExtent << ' ' << shadow.Distance
                     << ' ' << shadow.NearClip << ' ' << shadow.FarClip
                     << ' ' << shadow.MinBias << ' ' << shadow.SlopeBias;
                const auto& local = light.LocalShadows;
                file << ' ' << light.InnerAngleDegrees << ' ' << light.OuterAngleDegrees
                     << ' ' << (local.Enabled ? 1 : 0) << ' ' << local.NearClip
                     << ' ' << local.MinBias << ' ' << local.SlopeBias;
                const auto writeFilter = [&](const ShadowFilterSettings& filter) {
                    file << ' ' << (filter.Enabled ? 1 : 0) << ' ' << static_cast<int>(filter.Quality)
                         << ' ' << filter.Radius
                         << ' ' << static_cast<int>(filter.Mode) << ' ' << filter.SourceRadius
                         << ' ' << filter.AngularRadiusDegrees << ' ' << filter.MaxRadius << ' ' << filter.SearchRadius;
                };
                writeFilter(shadow.Filter);
                writeFilter(local.Filter);
                file << ' ' << (shadow.UseCSM ? 1 : 0) << ' ' << shadow.ShadowDistance
                     << ' ' << shadow.SplitLambda << ' ' << shadow.CascadeBlendRatio
                     << ' ' << shadow.DistanceFadeRatio << ' ' << shadow.DepthPadding
                     << ' ' << shadow.TexelBias << ' ' << shadow.SlopeTexelBias << ' ' << shadow.MaxSoftnessWorld;
            }
            const bool isPlayerSpawn = playerSpawn && entity.ID == playerSpawn->ID;
            file << ' ' << (isPlayerSpawn ? 1 : 0) << ' ' << (entity.Animator ? 1 : 0);
            if (entity.Animator)
            {
                const auto& animator = *entity.Animator;
                if (!asset || (!animator.StateMachine && (isPlayerSpawn || !animator.ResolveClip(*asset))))
                    throw InvalidAnimator(entity.Name, animator);
                file << ' ' << std::quoted(animator.ClipName) << ' ' << (animator.Loop ? 1 : 0)
                     << ' ' << animator.PlaybackSpeed << ' ' << (animator.StateMachine ? 1 : 0);
                if (animator.StateMachine)
                {
                    const auto error = isPlayerSpawn ? ValidatePlayerGroundMachine(*animator.StateMachine, *asset)
                                                     : ValidateAnimationStateMachine(*animator.StateMachine, *asset);
                    if (!error.empty()) throw InvalidStateMachine(entity.Name, error);
                    WriteStateMachine(file, *animator.StateMachine);
                }
            }
            file << ' ' << (entity.ReflectionProbe ? 1 : 0);
            if (entity.ReflectionProbe)
            {
                const auto& probe = *entity.ReflectionProbe;
                if (!probe.IsValid())
                    throw std::runtime_error("Invalid reflection probe on entity '" + entity.Name + "'");
                file << ' ' << static_cast<int>(probe.Enabled) << ' ' << probe.CaptureFar
                     << ' ' << probe.InnerRadius << ' ' << probe.OuterRadius;
            }
            file << '\n';
        }

        // 只有临时文件完整关闭后，才替换已有场景文件。
        file.close();
        std::filesystem::rename(temporaryPath, path);
    }
    catch (...)
    {
        std::error_code cleanupError;
        std::filesystem::remove(temporaryPath, cleanupError);
        throw;
    }
}

Scene SceneSerializer::Load(const std::filesystem::path& path)
{
    std::ifstream file(path);
    if (!file)
        throw std::runtime_error("Cannot open scene file: " + path.string());

    file.imbue(std::locale::classic());

    std::string signature;
    int version = 0;
    if (!(file >> signature >> version) ||
        signature != "MYENGINE_SCENE" || version < 1 || version > SceneVersion)
    {
        throw std::runtime_error("Unsupported scene file format or version");
    }

    std::size_t entityCount = 0;
    if (!(file >> entityCount) || entityCount > MaxSceneEntities)
        throw std::runtime_error("Invalid scene entity count");

    Scene loaded;
    if (version >= 15)
    {
        auto& environment = loaded.Environment();
        std::string marker;
        std::string hdrPath;
        int enabled = 0, skybox = 0;
        if (!(file >> marker >> std::quoted(hdrPath) >> enabled >> environment.Intensity >>
            environment.RotationDegrees >> skybox) || marker != "Environment" ||
            (enabled != 0 && enabled != 1) || (skybox != 0 && skybox != 1))
            throw std::runtime_error("Invalid environment record");
        environment.SourcePath = std::filesystem::path(std::u8string(hdrPath.begin(), hdrPath.end())).lexically_normal();
        environment.Enabled = enabled != 0;
        environment.ShowSkybox = skybox != 0;
        if (version >= 22)
        {
            auto& fog = environment.Fog;
            int procedural = 0, fogEnabled = 0, matchSky = 0;
            if (!(file >> marker >> procedural >> fogEnabled >> matchSky >>
                fog.Color.x >> fog.Color.y >> fog.Color.z >> fog.Density >>
                fog.StartDistance >> fog.BaseHeight >> fog.HeightFalloff) ||
                marker != "Atmosphere" || (procedural != 0 && procedural != 1) ||
                (fogEnabled != 0 && fogEnabled != 1) || (matchSky != 0 && matchSky != 1))
                throw std::runtime_error("Invalid atmosphere record");
            environment.UseProceduralSky = procedural != 0;
            fog.Enabled = fogEnabled != 0;
            fog.MatchProceduralSky = matchSky != 0;
        }
        ValidateEnvironment(environment);
    }
    std::unordered_map<std::filesystem::path, std::shared_ptr<const Model>> models;
    TextureCache textures;
    for (std::size_t i = 0; i < entityCount; ++i)
    {
        std::string marker;
        std::string name;
        std::string modelPath;
        TransformComponent transform;

        if (!(file >> marker >> std::quoted(name)
                   >> transform.Position.x >> transform.Position.y >> transform.Position.z
                   >> transform.RotationDegrees.x >> transform.RotationDegrees.y
                   >> transform.RotationDegrees.z
                   >> transform.Scale.x >> transform.Scale.y >> transform.Scale.z
                   >> std::quoted(modelPath)) ||
            marker != "entity")
        {
            throw std::runtime_error("Invalid entity record " + std::to_string(i + 1));
        }
        ValidateTransform(transform);

        std::optional<CameraComponent> camera;
        bool makePrimary = false;
        // 版本 1 的实体记录在模型路径处结束。
        if (version >= 2)
        {
            int hasCamera = 0;
            if (!(file >> hasCamera) || (hasCamera != 0 && hasCamera != 1))
                throw std::runtime_error("Invalid camera flag");

            if (hasCamera == 1)
            {
                int primaryFlag = 0;
                CameraComponent settings;
                if (!(file >> primaryFlag >> settings.FovDegrees
                           >> settings.NearClip >> settings.FarClip) ||
                    (primaryFlag != 0 && primaryFlag != 1) || !settings.IsValid())
                {
                    throw std::runtime_error("Invalid camera settings");
                }

                makePrimary = primaryFlag == 1;
                if (makePrimary && loaded.PrimaryCamera())
                    throw std::runtime_error("Multiple primary cameras");

                camera = settings;
            }
        }

        std::optional<NativeScriptComponent> script;
        if (version >= 3)
        {
            int hasScript = 0;
            if (!(file >> hasScript) || (hasScript != 0 && hasScript != 1))
                throw std::runtime_error("Invalid native script flag");

            if (hasScript == 1)
            {
                std::string type;
                NativeScriptComponent settings;
                if (!(file >> type >> settings.DegreesPerSecond) ||
                    type != "Rotate" || !settings.IsValid())
                {
                    throw std::runtime_error("Invalid native script settings");
                }
                script = settings;
            }
        }

        std::optional<BoxPhysicsComponent> physics;
        if (version >= 4)
        {
            int hasPhysics = 0;
            if (!(file >> hasPhysics) || (hasPhysics != 0 && hasPhysics != 1))
                throw std::runtime_error("Invalid box physics flag");

            if (hasPhysics == 1)
            {
                BoxPhysicsComponent settings;
                int type = 0;
                auto& half = settings.Collider.HalfExtents;
                auto& offset = settings.Collider.Offset;
                if (!(file >> type >> settings.Body.Friction >> settings.Body.Restitution
                           >> half.x >> half.y >> half.z >> offset.x >> offset.y >> offset.z) ||
                    (type != 0 && type != 1))
                    throw std::runtime_error("Invalid box physics record");

                settings.Body.Type = type == 1 ? RigidBodyType::Dynamic : RigidBodyType::Static;
                if (version >= 17 && !(file >> settings.Body.MassKg))
                    throw std::runtime_error("Invalid rigid body mass");
                if (!settings.IsValid())
                    throw std::runtime_error("Invalid box physics settings");
                physics = settings;
            }
        }

        std::optional<TerrainSettings> terrain;
        if (version >= 7)
        {
            int hasTerrain = 0;
            if (!(file >> hasTerrain) || (hasTerrain != 0 && hasTerrain != 1))
                throw std::runtime_error("Invalid terrain flag");
            if (hasTerrain == 1)
            {
                std::string heightmap;
                auto& value = terrain.emplace();
                if (!(file >> std::quoted(heightmap) >> value.CellSize >> value.HeightScale >> value.MetersPerTile) ||
                    !value.IsValid() || !modelPath.empty() || physics)
                    throw std::runtime_error("Invalid terrain settings");
                value.Heightmap = std::filesystem::path(std::u8string(heightmap.begin(), heightmap.end()));
                if (version >= 8)
                {
                    int collision = 0;
                    if (!(file >> collision) || (collision != 0 && collision != 1))
                        throw std::runtime_error("Invalid terrain collision flag");
                    value.EnableCollision = collision == 1;
                }
            }
        }

        MaterialOverrides overrides;
        if (version >= 5)
            overrides = ReadMaterialOverrides(file, !modelPath.empty() || terrain.has_value(), textures, version);

        std::optional<LightComponent> light;
        if (version >= 6)
        {
            int hasLight = 0;
            if (!(file >> hasLight) || (hasLight != 0 && hasLight != 1))
                throw std::runtime_error("Invalid light flag");
            if (hasLight == 1)
            {
                auto& value = light.emplace();
                int type = 0, enabled = 0;
                if (!(file >> type >> enabled >> value.Color.r >> value.Color.g >> value.Color.b
                           >> value.Intensity >> value.Range) ||
                    (type < 0 || type > (version >= 11 ? 2 : 1)) || (enabled != 0 && enabled != 1))
                    throw std::runtime_error("Invalid light record");
                value.Type = static_cast<LightType>(type);
                if (version >= 10)
                {
                    auto& shadow = value.Shadows;
                    int castsShadow = 0;
                    if (!(file >> castsShadow >> shadow.Center.x >> shadow.Center.y >> shadow.Center.z
                        >> shadow.HalfExtent >> shadow.Distance >> shadow.NearClip >> shadow.FarClip
                        >> shadow.MinBias >> shadow.SlopeBias) || (castsShadow != 0 && castsShadow != 1))
                        throw std::runtime_error("Invalid shadow record");
                    shadow.Enabled = castsShadow == 1;
                }
                if (version >= 11)
                {
                    auto& local = value.LocalShadows;
                    int enabledShadow = 0;
                    if (!(file >> value.InnerAngleDegrees >> value.OuterAngleDegrees >> enabledShadow
                        >> local.NearClip >> local.MinBias >> local.SlopeBias) ||
                        (enabledShadow != 0 && enabledShadow != 1))
                        throw std::runtime_error("Invalid local shadow record");
                    local.Enabled = enabledShadow == 1;
                }
                if (version >= 12)
                {
                    const auto readFilter = [&](ShadowFilterSettings& filter) {
                        int active = 0, quality = 0;
                        if (!(file >> active >> quality >> filter.Radius) || (active != 0 && active != 1) ||
                            quality < 0 || quality > 2)
                            throw std::runtime_error("Invalid shadow filter record");
                        filter.Enabled = active == 1;
                        filter.Quality = static_cast<ShadowFilterQuality>(quality);
                        if (version >= 13)
                        {
                            int mode = 0;
                            if (!(file >> mode >> filter.SourceRadius >> filter.AngularRadiusDegrees
                                >> filter.MaxRadius >> filter.SearchRadius) || (mode != 0 && mode != 1))
                                throw std::runtime_error("Invalid PCSS record");
                            filter.Mode = static_cast<ShadowFilterMode>(mode);
                        }
                        if (!filter.IsValid()) throw std::runtime_error("Invalid shadow filter settings");
                    };
                    readFilter(value.Shadows.Filter);
                    readFilter(value.LocalShadows.Filter);
                }
                if (version >= 14)
                {
                    auto& shadow = value.Shadows;
                    int csm = 0;
                    if (!(file >> csm >> shadow.ShadowDistance >> shadow.SplitLambda >> shadow.CascadeBlendRatio
                        >> shadow.DistanceFadeRatio >> shadow.DepthPadding >> shadow.TexelBias
                        >> shadow.SlopeTexelBias >> shadow.MaxSoftnessWorld) || (csm != 0 && csm != 1))
                        throw std::runtime_error("Invalid CSM record");
                    shadow.UseCSM = csm == 1;
                }
                value.Enabled = enabled == 1;
                if (!value.IsValid())
                    throw std::runtime_error("Invalid light settings");
            }
        }

        int playerSpawnFlag = 0;
        if (version >= 18 && (!(file >> playerSpawnFlag) || (playerSpawnFlag != 0 && playerSpawnFlag != 1)))
            throw std::runtime_error("Invalid player spawn flag");

        std::optional<AnimatorComponent> animator;
        if (version >= 19)
        {
            int hasAnimator = 0;
            if (!(file >> hasAnimator) || (hasAnimator != 0 && hasAnimator != 1))
                throw std::runtime_error("Invalid Animator flag on entity '" + name + "'");
            if (hasAnimator)
            {
                auto& value = animator.emplace();
                int loop = 0;
                if (!(file >> std::quoted(value.ClipName) >> loop >> value.PlaybackSpeed) ||
                    (loop != 0 && loop != 1) || (playerSpawnFlag && version < 21))
                    throw InvalidAnimator(name, value);
                value.Loop = loop == 1;
                if (version >= 20)
                {
                    int hasMachine = 0;
                    if (!(file >> hasMachine) || (hasMachine != 0 && hasMachine != 1))
                        throw InvalidStateMachine(name, "invalid mode flag.");
                    if (hasMachine) value.StateMachine = ReadStateMachine(file, name);
                }
            }
        }

        std::optional<ReflectionProbeComponent> probe;
        if (version >= 23)
        {
            int hasProbe = 0;
            if (!(file >> hasProbe) || (hasProbe != 0 && hasProbe != 1))
                throw std::runtime_error("Invalid reflection probe flag on entity '" + name + "'");
            if (hasProbe)
            {
                auto& value = probe.emplace();
                int enabled = 0;
                if (!(file >> enabled >> value.CaptureFar >> value.InnerRadius >> value.OuterRadius) ||
                    (enabled != 0 && enabled != 1) || !value.IsValid())
                    throw std::runtime_error("Invalid reflection probe on entity '" + name + "'");
                value.Enabled = enabled != 0;
            }
        }

        std::shared_ptr<const Model> asset;
        if (!modelPath.empty())
        {
            const auto source = std::filesystem::path(
                std::u8string(modelPath.begin(), modelPath.end())).lexically_normal();
            auto existing = models.find(source);
            if (existing == models.end())
                existing = models.emplace(source, std::make_shared<Model>(source)).first;

            asset = existing->second;
        }

        const auto id = loaded.CreateEntity(
            name, transform, std::move(asset), std::move(camera));
        if (terrain && !loaded.SetTerrain(id, std::move(*terrain)))
            throw std::runtime_error("Could not create terrain");
        if (auto* model = loaded.FindModel(id))
            model->Overrides = std::move(overrides);
        if (makePrimary)
            loaded.SetPrimaryCamera(id);
        if (script)
            loaded.SetNativeScript(id, std::move(script));
        if (physics)
            loaded.SetBoxPhysics(id, std::move(physics));
        if (light)
            loaded.SetLight(id, std::move(light));
        if (probe)
            loaded.SetReflectionProbe(id, std::move(probe));
        if (playerSpawnFlag && (loaded.PlayerSpawn() || !loaded.SetPlayerSpawn(id)))
            throw std::runtime_error("Invalid or duplicate player spawn entity");
        // 模型加载完成后再验证状态机及片段名称；v19 中的 Animator 仍是单片段模式。
        if (animator && animator->StateMachine)
        {
            const auto* model = loaded.FindModel(id);
            if (!model) throw InvalidStateMachine(name, "missing model.");
            const auto error = playerSpawnFlag ? ValidatePlayerGroundMachine(*animator->StateMachine, *model->Asset)
                                               : ValidateAnimationStateMachine(*animator->StateMachine, *model->Asset);
            if (!error.empty()) throw InvalidStateMachine(name, error);
        }
        if (animator && !loaded.SetAnimator(id, *animator))
            throw InvalidAnimator(name, *animator);
    }

    file >> std::ws;
    if (file.bad() || !file.eof())
        throw std::runtime_error("Unexpected data at end of scene file");

    return loaded;
}

} // namespace MyEngine
