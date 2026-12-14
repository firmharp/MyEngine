// 文件职责：按渲染快照分配各灯阴影数组层，绘制方向光、点光源、聚光灯及方向光 CSM 深度。
// 上传灯光、材质和级联 UBO 数据，绘制场景到目标帧缓冲，并建立本帧拾取编号映射。

#include <MyEngine/Renderer/SceneRenderer.h>
#include <MyEngine/Renderer/Framebuffer.h>
#include <MyEngine/Renderer/SSAOPass.h>
#include <MyEngine/Renderer/Model.h>
#include <MyEngine/Renderer/CascadedShadows.h>
#include <MyEngine/Core/Log.h>
#include "DrawModelPart.h"
#include "SceneVisibility.h"
#include <glad/gl.h>
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>
#include <chrono>
#include <algorithm>
#include <stdexcept>

namespace MyEngine {

    namespace {
        struct alignas(16) CascadeGPUData
        {
            std::array<glm::mat4,16> Matrices{};
            std::array<glm::vec4,16> Depth{};
            std::array<glm::vec4,16> Bias{};
            std::array<glm::vec4,4> Splits{};
            std::array<glm::vec4,4> Settings{};
            std::array<glm::ivec4,4> Info{};
        };
        static_assert(sizeof(CascadeGPUData) == 1728);
        // 绑定点 3 仅在场景绘制期间使用，退出时恢复调用方的范围绑定和通用绑定。
        struct CascadeBufferScope
        {
            GLint Generic = 0, Indexed = 0;
            GLint64 Offset = 0, Size = 0;
            CascadeBufferScope(GLuint buffer, const CascadeGPUData& data)
            {
                glGetIntegerv(GL_UNIFORM_BUFFER_BINDING, &Generic);
                glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, 3, &Indexed);
                glGetInteger64i_v(GL_UNIFORM_BUFFER_START, 3, &Offset);
                glGetInteger64i_v(GL_UNIFORM_BUFFER_SIZE, 3, &Size);
                glBindBuffer(GL_UNIFORM_BUFFER, buffer);
                glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(data), &data);
                glBindBufferBase(GL_UNIFORM_BUFFER, 3, buffer);
                glBindBuffer(GL_UNIFORM_BUFFER, Generic);
            }
            ~CascadeBufferScope()
            {
                if (Indexed && Size > 0) glBindBufferRange(GL_UNIFORM_BUFFER, 3, Indexed,
                    static_cast<GLintptr>(Offset), static_cast<GLsizeiptr>(Size));
                else glBindBufferBase(GL_UNIFORM_BUFFER, 3, Indexed);
                glBindBuffer(GL_UNIFORM_BUFFER, Generic);
            }
        };

        struct EnableCapabilityScope
        {
            GLenum Capability;
            bool Restore;
            EnableCapabilityScope(GLenum capability, bool enabled)
                : Capability(capability), Restore(enabled && !glIsEnabled(capability))
            {
                if (Restore) glEnable(Capability);
            }
            ~EnableCapabilityScope()
            {
                if (Restore) glDisable(Capability);
            }
        };

        struct ProbeSelection
        {
            std::array<const RenderReflectionProbe*, 2> Probes{};
            std::array<float, 2> Weights{};
        };

        ProbeSelection SelectReflectionProbes(std::span<const RenderReflectionProbe> probes, const glm::vec3& center)
        {
            ProbeSelection selection;
            for (const auto& probe : probes)
            {
                const float distance = glm::distance(center, probe.Position);
                const float weight = 1.0F - glm::smoothstep(probe.InnerRadius, probe.OuterRadius, distance);
                if (weight > selection.Weights[0])
                {
                    selection.Probes[1] = selection.Probes[0];
                    selection.Weights[1] = selection.Weights[0];
                    selection.Probes[0] = &probe;
                    selection.Weights[0] = weight;
                }
                else if (weight > selection.Weights[1])
                {
                    selection.Probes[1] = &probe;
                    selection.Weights[1] = weight;
                }
            }
            const float divisor = std::max(1.0F, selection.Weights[0] + selection.Weights[1]);
            for (auto& weight : selection.Weights) weight /= divisor;
            return selection;
        }
    }

    EntityID SceneRenderResult::ResolvePickIndex(int index) const
    {
        if (index < 0 || static_cast<std::size_t>(index) >= PickEntities.size())
            return 0;
        return PickEntities[static_cast<std::size_t>(index)];
    }

    SceneRenderer::SceneRenderer(const std::filesystem::path& vertexPath,
        const std::filesystem::path& fragmentPath,
        const std::filesystem::path& shadowVertexPath,
        const std::filesystem::path& shadowFragmentPath)
        : m_ModelShader(vertexPath, fragmentPath),
          m_ShadowShader(shadowVertexPath, shadowFragmentPath),
          m_WhiteDiffuse(std::array<unsigned char, 4>{255, 255, 255, 255}),
          m_BlackSpecular(std::array<unsigned char, 4>{0, 0, 0, 255}),
          m_ModelVertexPath(vertexPath),
          m_ShaderDirectory(fragmentPath.parent_path()),
          m_Visibility(std::make_unique<SceneVisibility>())
    {
        m_ModelShader.BindUniformBlock("DirectionalCSM", 3);
        GLint previous = 0;
        glGetIntegerv(GL_UNIFORM_BUFFER_BINDING, &previous);
        glGenBuffers(1, &m_CascadeBuffer);
        glBindBuffer(GL_UNIFORM_BUFFER, m_CascadeBuffer);
        glBufferData(GL_UNIFORM_BUFFER, sizeof(CascadeGPUData), nullptr, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_UNIFORM_BUFFER, previous);
    }
    SceneRenderer::~SceneRenderer()
    {
        glDeleteBuffers(1, &m_CascadeBuffer);
    }

    EnvironmentPass& SceneRenderer::GetEnvironmentPass() const
    {
        if (!m_EnvironmentPass)
            m_EnvironmentPass = std::make_unique<EnvironmentPass>(m_ShaderDirectory);
        return *m_EnvironmentPass;
    }

    std::shared_ptr<const EnvironmentLighting> SceneRenderer::LoadEnvironment(
        const std::filesystem::path& source) const
    {
        return GetEnvironmentPass().Bake(source);
    }

    std::shared_ptr<const ReflectionProbeTexture> SceneRenderer::BakeReflectionProbe(
        const Scene& scene, const glm::vec3& position, float captureFar, EntityID excludedEntity) const
    {
        constexpr float nearClip = 0.1F;
        if (!std::isfinite(captureFar) || captureFar <= nearClip ||
            !std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
            throw std::invalid_argument("Reflection probe needs a finite position and capture far above 0.1");

        // 与 ibl_fullscreen.vert 的 Cubemap 方向一致，特别是上下两面的 up。
        constexpr glm::vec3 directions[] = {{1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}};
        constexpr glm::vec3 ups[] = {{0,-1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}, {0,-1,0}, {0,-1,0}};
        const auto projection = glm::perspective(glm::radians(90.0F), 1.0F, nearClip, captureFar);
        RenderSettings settings;
        settings.EnablePicking = false;
        settings.Visibility = VisibilityMode::BVH;
        settings.CaptureReflectionProbe = true;
        settings.ExcludeFromCapture = excludedEntity;
        return GetEnvironmentPass().BakeProbe([&](Framebuffer& target, int face) {
            const RenderCamera camera{glm::lookAt(position, position + directions[face], ups[face]), projection, position};
            (void)Render(RenderSnapshot::Capture(scene, camera, settings, 0), target);
        });
    }

    Framebuffer* SceneRenderer::GetMultisampleTarget(const Framebuffer& target, int samples) const
    {
        if (samples == 1)
        {
            // 用户再次开启时可以重试；已创建的附件保留供后续切换复用。
            m_MultisampleUnavailable = false;
            return nullptr;
        }
        if (samples != 4)
            throw std::invalid_argument("Scene renderer supports 1 or 4 samples");
        if (m_MultisampleTarget && m_MultisampleTarget->Width() == target.Width() &&
            m_MultisampleTarget->Height() == target.Height() &&
            m_MultisampleTarget->ColorFormat() == target.ColorFormat() &&
            m_MultisampleTarget->HasDepth() == target.HasDepth())
            return m_MultisampleTarget.get();
        if (m_MultisampleUnavailable)
            return nullptr;

        try
        {
            m_MultisampleTarget = std::make_unique<Framebuffer>(target.Width(), target.Height(),
                FramebufferOptions{.ColorFormat = target.ColorFormat(), .EnablePicking = false,
                    .EnableDepth = target.HasDepth(), .Samples = samples});
        }
        catch (const std::runtime_error& error)
        {
            m_MultisampleUnavailable = true;
            Log::Warn("4x MSAA unavailable; using single-sample rendering: ", error.what());
            return nullptr;
        }
        return m_MultisampleTarget.get();
    }

    void SceneRenderer::RenderPicking(const RenderSnapshot& snapshot, Framebuffer& target,
        std::span<const std::size_t> visibleItems) const
    {
        const auto& settings = snapshot.Settings();
        const bool writePicking = settings.EnablePicking && target.HasPicking();
        // 如果调用方显式请求可采样深度，也填充这张单采样深度纹理。
        const bool drawGeometry = writePicking || target.DepthTextureID() != 0;
        if (drawGeometry && !m_PickingShader)
            m_PickingShader = std::make_unique<Shader>(m_ModelVertexPath, m_ShaderDirectory / "pick.frag");

        target.Begin(settings.ClearColor);
        if (!drawGeometry)
        {
            target.End();
            return;
        }

        GLint draw0 = 0, draw1 = 0;
        glGetIntegerv(GL_DRAW_BUFFER0, &draw0);
        glGetIntegerv(GL_DRAW_BUFFER1, &draw1);
        const GLenum pickingBuffers[]{GL_NONE, static_cast<GLenum>(writePicking ? GL_COLOR_ATTACHMENT1 : GL_NONE)};
        glDrawBuffers(2, pickingBuffers);
        const auto endPass = [&] {
            const GLenum previousBuffers[]{static_cast<GLenum>(draw0), static_cast<GLenum>(draw1)};
            glDrawBuffers(2, previousBuffers);
            Shader::Unbind();
            target.End();
        };

        try
        {
            // 复用模型顶点着色器，拾取与常规绘制使用相同的裁剪空间坐标。
            m_PickingShader->Bind();
            m_PickingShader->SetMat4("viewMatrix", snapshot.Camera().View);
            m_PickingShader->SetMat4("projectionMatrix", snapshot.Camera().Projection);
            for (const auto i : visibleItems)
            {
                const auto& item = snapshot.Items()[i];
                m_PickingShader->SetMat4("transform", item.WorldTransform);
                m_PickingShader->SetInt("pickIndex", writePicking ? static_cast<int>(i) : -1);
                const auto& parts = item.Asset->Parts();
                for (std::size_t part = 0; part < parts.size(); ++part)
                {
                    BindModelPartPose(*m_PickingShader, item, part);
                    parts[part].Geometry->Draw();
                }
            }
        }
        catch (...)
        {
            endPass();
            throw;
        }
        endPass();
    }

    void SceneRenderer::BindMaterial(const Material& defaults, const MaterialOverrides& overrides) const
    {
        const auto& diffuse = overrides.DiffuseMap ? overrides.DiffuseMap : defaults.DiffuseMap;
        const auto& specular = overrides.SpecularMap ? overrides.SpecularMap : defaults.SpecularMap;
        const auto& normalMap = overrides.NormalMap ? overrides.NormalMap : defaults.NormalMap;
        // 每个子网格重新绑定所需贴图，并更新法线贴图开关。
        (diffuse ? *diffuse : m_WhiteDiffuse).Bind(0);
        (specular ? *specular : m_BlackSpecular).Bind(1);
        if (normalMap)
            normalMap->Bind(9);
        m_ModelShader.SetInt("u_HasNormalMap", normalMap ? 1 : 0);
        m_ModelShader.SetVec3("material.diffuseTint", overrides.DiffuseTint.value_or(defaults.DiffuseTint));
        m_ModelShader.SetFloat("material.shininess", overrides.Shininess.value_or(defaults.Shininess));
        // 合并当前子网格的默认材质与实体覆盖，逐项上传 uniform。
        m_ModelShader.SetInt("material.shadingModel",
            static_cast<int>(overrides.Shading.value_or(defaults.Shading)));
        m_ModelShader.SetFloat("material.metallic", overrides.Metallic.value_or(defaults.Metallic));
        m_ModelShader.SetFloat("material.roughness", overrides.Roughness.value_or(defaults.Roughness));
    }

    // 使用一份不可变快照绘制一帧：先准备灯光阴影，再计算相机视角的 SSAO，
    // 最后把场景线性颜色和可选的拾取编号写入 target。调用方随后负责 Bloom 和色调映射。
    // 返回值带有匹配本帧画面的拾取映射，以及供预览读取的 AO 纹理编号。
    SceneRenderResult SceneRenderer::Render(
        const RenderSnapshot& snapshot, Framebuffer& target) const
    {
        if (target.Samples() != 1)
            throw std::invalid_argument("Scene renderer needs a single-sample output");
        SceneRenderResult result;
        // 显示或读取拾取结果时，用帧号区分这份映射对应哪一帧画面。
        result.FrameNumber = snapshot.FrameNumber();
        const auto& settings = snapshot.Settings();
        auto* multisampled = GetMultisampleTarget(target, settings.MSAASamples);
        Framebuffer& sceneColor = multisampled ? *multisampled : target;
        result.SceneSamples = sceneColor.Samples();
        const auto& camera = snapshot.Camera();
        const auto& items = snapshot.Items();
        auto& visibility = result.Visibility;
        visibility.Items = items.size();
        const auto now = [] { return std::chrono::steady_clock::now(); };
        using Milliseconds = std::chrono::duration<double, std::milli>;
        if (settings.Visibility == VisibilityMode::BVH)
        {
            const auto start = now();
            visibility.Rebuilt = m_Visibility->Prepare(items);
            visibility.PrepareMs = Milliseconds(now() - start).count();
        }
        const auto queryVisible = [&](const glm::mat4& matrix, std::vector<std::size_t>& visible,
                                      std::size_t& tests) {
            const auto start = now();
            m_Visibility->Query(items, settings.Visibility, matrix, visible, tests);
            visibility.QueryMs += Milliseconds(now() - start).count();
        };
        std::vector<std::size_t> cameraItems;
        queryVisible(camera.Projection * camera.View, cameraItems, visibility.CameraBoxTests);
        visibility.CameraItems = cameraItems.size();
        const auto& environment = snapshot.Environment();
        // IBL 给模型提供环境照明，天空盒负责画背景。两个开关独立；
        // 编辑器单灯诊断会暂停 IBL，背景仍由 ShowSkybox 决定。
        const bool useIBL = settings.IsolatedLight == 0 &&
            (environment.UseProceduralSky || (environment.Asset && environment.Enabled));
        const auto& probes = snapshot.ReflectionProbes();
        const bool showSky = environment.ShowSkybox && (environment.UseProceduralSky || environment.Asset);
        const auto* environmentPass = useIBL || showSky || !probes.empty() ? &GetEnvironmentPass() : nullptr;
        // Cubemap 用贴图自身的坐标查找。场景环境绕 Y 轴旋转后，
        // 用相反角度把世界空间的法线、反射方向或天空视线转回贴图空间。
        const glm::mat4 worldToEnvironment = glm::rotate(glm::mat4(1.0F),
            glm::radians(-std::remainder(environment.RotationDegrees, 360.0F)), glm::vec3(0, 1, 0));

        // 先建立本帧映射，再切换 GPU 状态，分配失败不会留下未恢复的目标。
        if (settings.EnablePicking)
        {
            // 颜色渲染时，整数附件存的是 Items 中的下标 i；
            // 鼠标读回 i 后再查此表得到真实 EntityID，避免直接写入较大的 ID。
            result.PickEntities.reserve(snapshot.Items().size());
            for (const auto& item : snapshot.Items())
                result.PickEntities.push_back(item.Entity);
        }

        // 阴影准备阶段为每盏灯记录本帧用哪一层深度纹理，以及正式着色需要的采样参数。
        struct ShadowBinding
        {
            int Layer = -1; // -1 表示不采样阴影；多层灯保存起始层。
            glm::mat4 Matrix{1}; // 单层投影阴影使用的世界空间到光源裁剪空间矩阵。
            float MinBias = 0, SlopeBias = 0; // 深度比较的最小偏移及随表面入射角变化的偏移。
            ShadowFilterSettings Filter;
            // 裁剪距离用于解释深度值；投影比例和光源尺寸用于推算过滤足迹。
            float Near = 0.1F, Far = 100.0F, ProjectionScale = 1, SourceSize = 0;
        };
        // 三个数组的下标与快照中的对应灯光数组一致。各类阴影使用独立的纹理数组，
        // 所以层号分别从 0 开始。跳过无效阴影配置时，该灯的 Layer 保留 -1。
        std::vector<ShadowBinding> directional(snapshot.DirectionalLights().size());
        std::vector<ShadowBinding> points(snapshot.PointLights().size());
        std::vector<ShadowBinding> spots(snapshot.SpotLights().size());
        CascadeGPUData cascadeData{};
        std::vector<DirectionalCascades> cascades(directional.size());
        int directionalLayers = 0, pointLayers = 0, spotLayers = 0;
        for (std::size_t i = 0; i < directional.size(); ++i)
        {
            const auto& light = snapshot.DirectionalLights()[i];
            if (!light.Shadows.Enabled || !light.Shadows.IsValid() || glm::length(light.Direction) < 0.0001F) continue;
            const auto& shadowSettings = light.Shadows;
            if (shadowSettings.UseCSM)
            {
                // CSM 按相机的观察距离分段。每一级有自己的正交投影和深度图，
                // 让近处优先使用较密的阴影纹素，同时覆盖相机更远处。
                cascades[i] = BuildDirectionalCascades(snapshot, light);
                const auto& set = cascades[i];
                if (!set.Count) continue;
                directional[i].Layer = directionalLayers;
                directional[i].Filter = shadowSettings.Filter;
                directional[i].SourceSize = std::tan(glm::radians(shadowSettings.Filter.AngularRadiusDegrees));
                // UBO 每盏灯保存起始层、级联数、距离分割、混合范围与远端淡出等设置。
                cascadeData.Info[i] = {directionalLayers, set.Count, settings.DebugCascades ? 1 : 0, 0};
                cascadeData.Splits[i] = {set.Splits[0],set.Splits[1],set.Splits[2],set.Splits[3]};
                cascadeData.Settings[i] = {set.CameraNear,set.ShadowFar,
                    shadowSettings.CascadeBlendRatio,shadowSettings.DistanceFadeRatio};
                for (int level = 0; level < set.Count; ++level)
                {
                    const auto& c = set.Cascades[level];
                    // CPU 和 GLSL 都为每盏方向灯预留四个级联位置。
                    // WorldTexel 是一个阴影纹素覆盖的世界长度，用它把世界尺寸换成纹素数。
                    const auto index = i * 4 + level;
                    cascadeData.Matrices[index] = c.Matrix;
                    cascadeData.Depth[index] = {c.Near,c.Far,1.0F/(2*c.Extent),c.WorldTexel};
                    cascadeData.Bias[index] = {c.MinBias,c.SlopeBias,
                        shadowSettings.MaxSoftnessWorld/c.WorldTexel,0};
                }
                directionalLayers += set.Count;
                continue;
            }
            // 单级方向光围绕预设中心做一次正交投影。光线近乎竖直时换一个 up，
            // 避免它与观察方向平行而无法建立稳定的光源视图。
            const auto direction = glm::normalize(light.Direction);
            const auto up = std::abs(direction.y) > 0.99F ? glm::vec3(0,0,1) : glm::vec3(0,1,0);
            auto& binding = directional[i];
            binding.Layer = directionalLayers++;
            binding.MinBias = shadowSettings.MinBias;
            binding.SlopeBias = shadowSettings.SlopeBias;
            binding.Filter = shadowSettings.Filter;
            binding.Near = shadowSettings.NearClip;
            binding.Far = shadowSettings.FarClip;
            binding.ProjectionScale = 1.0F / (2 * shadowSettings.HalfExtent);
            binding.SourceSize = std::tan(glm::radians(binding.Filter.AngularRadiusDegrees));
            const float extent = shadowSettings.HalfExtent;
            binding.Matrix = glm::ortho(-extent, extent, -extent, extent, shadowSettings.NearClip, shadowSettings.FarClip) *
                glm::lookAt(shadowSettings.Center - direction * shadowSettings.Distance, shadowSettings.Center, up);
        }
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            // 点光向四周发光，先为它预留连续六层。每个面的视图在后面的深度绘制阶段生成，
            // 照明范围同时是阴影的最远距离。
            const auto& light = snapshot.PointLights()[i];
            if (!light.Shadows.Enabled || !light.Shadows.IsValid() || light.Range <= light.Shadows.NearClip) continue;
            points[i].Layer = pointLayers;
            points[i].MinBias = light.Shadows.MinBias;
            points[i].SlopeBias = light.Shadows.SlopeBias;
            points[i].Filter = light.Shadows.Filter;
            points[i].Near = light.Shadows.NearClip;
            points[i].Far = light.Range;
            points[i].SourceSize = light.Shadows.Filter.SourceRadius;
            pointLayers += 6;
        }
        for (std::size_t i = 0; i < spots.size(); ++i)
        {
            // 聚光灯的外锥角是半角，透视视场角用它的两倍覆盖整个光锥。
            // 光源视图从灯的位置看向光束方向，一盏灯只需一层深度图。
            const auto& light = snapshot.SpotLights()[i];
            if (!light.Shadows.Enabled || !light.Shadows.IsValid() || light.Range <= light.Shadows.NearClip) continue;
            auto& binding = spots[i];
            binding.Layer = spotLayers++;
            binding.MinBias = light.Shadows.MinBias;
            binding.SlopeBias = light.Shadows.SlopeBias;
            binding.Filter = light.Shadows.Filter;
            binding.Near = light.Shadows.NearClip;
            binding.Far = light.Range;
            binding.ProjectionScale = 1.0F / (2 * std::tan(glm::radians(light.OuterAngleDegrees)));
            binding.SourceSize = light.Shadows.Filter.SourceRadius;
            const auto direction = glm::normalize(light.Direction);
            const auto up = std::abs(direction.y) > 0.99F ? glm::vec3(0,0,1) : glm::vec3(0,1,0);
            binding.Matrix = glm::perspective(glm::radians(light.OuterAngleDegrees * 2), 1.0F,
                light.Shadows.NearClip, light.Range) * glm::lookAt(light.Position, light.Position + direction, up);
        }
        // 只在容量不足时扩容；空场景保留一层有效纹理，避免无效采样器绑定。
        const auto ensure = [](std::unique_ptr<ShadowMap>& map, int resolution, int layers) {
            if (!map || map->Layers() < layers)
                map = std::make_unique<ShadowMap>(resolution, false, std::max(1, layers));
        };
        ensure(m_DirectionalShadows, 2048, directionalLayers);
        ensure(m_PointShadows, 1024, pointLayers);
        ensure(m_SpotShadows, 2048, spotLayers);
        // 每层用自己的灯光视锥筛选，保留相机画面外仍能投影到该层的物体。
        // Shader 只写深度，不需绑定材质。点光用归一化径向距离，
        // 用同一距离规则比较六个朝向；方向光和聚光灯保留各自的投影深度。
        std::vector<std::size_t> shadowItems;
        const auto drawDepth = [&](ShadowMap& map, int layer, const glm::mat4& matrix,
            bool radial, glm::vec3 position, float farClip) {
            queryVisible(matrix, shadowItems, visibility.ShadowBoxTests);
            map.Begin(layer);
            try
            {
                m_ShadowShader.Bind();
                m_ShadowShader.SetMat4("lightSpaceMatrix", matrix);
                m_ShadowShader.SetInt("radialDepth", radial ? 1 : 0);
                m_ShadowShader.SetVec3("lightPosition", position);
                m_ShadowShader.SetFloat("lightFar", farClip);
                for (const auto index : shadowItems)
                {
                    const auto& item = items[index];
                    visibility.ShadowDraws += item.Asset->Parts().size();
                    m_ShadowShader.SetMat4("transform", item.WorldTransform);
                    const auto& parts = item.Asset->Parts();
                    for (std::size_t part = 0; part < parts.size(); ++part)
                    {
                        BindModelPartPose(m_ShadowShader, item, part);
                        parts[part].Geometry->Draw();
                    }
                }
                map.End();
            }
            // 深度绘制异常时也结束阴影目标，恢复进入该层之前的帧缓冲和视口。
            catch (...) { map.End(); throw; }
        };
        // 方向光选每级各画一层（CSM），或使用预先算好的单个投影矩阵。
        for (std::size_t i = 0; i < directional.size(); ++i)
        {
            const auto& binding = directional[i];
            if (binding.Layer < 0) continue;
            if (cascades[i].Count)
            {
                for (int level = 0; level < cascades[i].Count; ++level)
                    drawDepth(*m_DirectionalShadows, binding.Layer + level, cascades[i].Cascades[level].Matrix,
                        false, glm::vec3(0), 1);
            }
            else drawDepth(*m_DirectionalShadows, binding.Layer, binding.Matrix, false, glm::vec3(0), 1);
        }
        // 点光六个朝向分别覆盖 ±X、±Y、±Z，每次用 90° 投影绘制一个面。
        // 朝向和 up 的组合要与 model.frag 的点光阴影查找保持一致。
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            if (points[i].Layer < 0) continue;
            const auto& light = snapshot.PointLights()[i];
            const auto projection = glm::perspective(glm::radians(90.0F), 1.0F, light.Shadows.NearClip, light.Range);
            const glm::vec3 directions[] = {{1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}};
            const glm::vec3 ups[] = {{0,-1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}, {0,-1,0}, {0,-1,0}};
            for (int face = 0; face < 6; ++face)
                drawDepth(*m_PointShadows, points[i].Layer + face, projection * glm::lookAt(light.Position,
                    light.Position + directions[face], ups[face]), true, light.Position, light.Range);
        }
        // 聚光灯矩阵已在准备阶段算好，逐灯写入对应阴影层。
        for (const auto& binding : spots)
            if (binding.Layer >= 0) drawDepth(*m_SpotShadows, binding.Layer, binding.Matrix, false, glm::vec3(0), 1);

        // 环境遮蔽使用当前相机快照，独立于灯光的阴影贴图。
        // SSAOPass 先用相机重画深度和几何法线，再估算和平滑 AO。
        // 正式着色按像素读取它以衰减环境漫反射，预览也共享这张纹理。
        // 关闭 SSAO 或强度为零时跳过通道，结果中的纹理编号保留为 0。
        if (settings.SSAO.Enabled && settings.SSAO.Strength != 0.0F)
        {
            if (!m_SSAOPass)
                m_SSAOPass = std::make_unique<SSAOPass>(m_ShaderDirectory);
            result.AmbientOcclusionTexture = m_SSAOPass->Render(
                snapshot, target.Width(), target.Height(), cameraItems).ColorTextureID();
        }

        // 阴影目标已解除绑定，现在才能在正常场景 Shader 中采样其深度。
        // CSM 参数按 std140 布局一次上传到 UBO。作用域结束后恢复原 UBO 绑定；
        // Cubemap 无缝采样同样只在需要环境纹理的这一段生效。
        const CascadeBufferScope cascadeScope(m_CascadeBuffer, cascadeData);
        const EnableCapabilityScope seamlessScope(GL_TEXTURE_CUBE_MAP_SEAMLESS,
            (environmentPass != nullptr && !environment.UseProceduralSky) || !probes.empty());
        const EnableCapabilityScope multisampleScope(GL_MULTISAMPLE, multisampled != nullptr);
        // MSAA 路径先写内部颜色和深度目标，单采样路径直接写输出和拾取附件。
        sceneColor.Begin(settings.ClearColor);
        try
        {
            // 先铺天空，再由模型覆盖颜色和拾取编号。天空与模型在同一个线性 HDR 目标中应用雾。
            if (showSky)
                environmentPass->DrawSky(environment, snapshot.Sky(), camera, worldToEnvironment);
            m_ModelShader.Bind();
            UploadAtmosphere(m_ModelShader, environment, snapshot.Sky());
            // 各类阴影图分别绑定到纹理单元 2、3、4。采样时仍需用灯的 Layer 选择正确的切片。
            m_DirectionalShadows->Bind(2);
            m_SpotShadows->Bind(3);
            m_PointShadows->Bind(4);
            m_ModelShader.SetInt("u_ShadowMap", 2);
            m_ModelShader.SetInt("u_SpotShadowMap", 3);
            m_ModelShader.SetInt("u_PointShadowMap", 4);
            // prefix 指向 GLSL 灯光数组的一个元素。共用的上传逻辑把每盏灯的层号、
            // 变换矩阵和 PCF/PCSS 参数写入该元素，CSM 每级的专用数据走上面的 UBO。
            const auto uploadShadow = [&](const std::string& prefix, const ShadowBinding& binding) {
                m_ModelShader.SetInt(prefix + "shadowLayer", binding.Layer);
                m_ModelShader.SetMat4(prefix + "lightSpace", binding.Matrix);
                m_ModelShader.SetFloat(prefix + "minBias", binding.MinBias);
                m_ModelShader.SetFloat(prefix + "slopeBias", binding.SlopeBias);
                m_ModelShader.SetInt(prefix + "pcfEnabled", binding.Filter.Enabled ? 1 : 0);
                m_ModelShader.SetInt(prefix + "pcfQuality", static_cast<int>(binding.Filter.Quality));
                m_ModelShader.SetFloat(prefix + "pcfRadius", binding.Filter.Radius);
                m_ModelShader.SetInt(prefix + "pcssMode", static_cast<int>(binding.Filter.Mode));
                m_ModelShader.SetFloat(prefix + "sourceSize", binding.SourceSize);
                m_ModelShader.SetFloat(prefix + "shadowNear", binding.Near);
                m_ModelShader.SetFloat(prefix + "shadowFar", binding.Far);
                m_ModelShader.SetFloat(prefix + "projectionScale", binding.ProjectionScale);
                m_ModelShader.SetFloat(prefix + "maxPcssRadius", binding.Filter.MaxRadius);
                m_ModelShader.SetFloat(prefix + "searchRadius", binding.Filter.SearchRadius);
            };
            // 先告诉模型 Shader 每种贴图从哪里读。材质图由 BindMaterial 按子网格更换，
            // 而 AO 是本帧共用的屏幕空间纹理。关闭 SSAO 时 Shader 用 1 代表无遮挡。
            m_ModelShader.SetInt("material.texture_diffuse1", 0);
            m_ModelShader.SetInt("material.texture_specular1", 1);
            m_ModelShader.SetInt("u_NormalMap", 9);
            m_ModelShader.SetInt("u_SSAOMap", 10);
            m_ModelShader.SetInt("u_UseSSAO", result.AmbientOcclusionTexture != 0);
            if (result.AmbientOcclusionTexture)
            {
                glActiveTexture(GL_TEXTURE10);
                glBindTexture(GL_TEXTURE_2D, result.AmbientOcclusionTexture);
            }
            // 相机和常量环境光在整帧场景绘制中共用。
            m_ModelShader.SetMat4("viewMatrix", camera.View);
            m_ModelShader.SetMat4("projectionMatrix", camera.Projection);
            m_ModelShader.SetVec3("cameraPos", camera.Position);
            m_ModelShader.SetVec3("u_AmbientLight", settings.AmbientLight);
            // 即使关闭 IBL，各类采样器也要使用不同的纹理单元。
            m_ModelShader.SetInt("u_IrradianceMap", 5);
            m_ModelShader.SetInt("u_PrefilterMap", 6);
            m_ModelShader.SetInt("u_BRDFLUT", 7);
            m_ModelShader.SetInt("u_ProbeA", 11);
            m_ModelShader.SetInt("u_ProbeB", 12);
            m_ModelShader.SetVec3("u_ProbeWeights", {0.0F, 0.0F, 1.0F});
            m_ModelShader.SetInt("u_UseIBL", useIBL ? 1 : 0);
            if (useIBL || !probes.empty()) environmentPass->BindBrdfLut(7);
            if (useIBL)
            {
                // 辐照度图供环境漫反射；镜面反射按粗糙度选预过滤层，
                // 再结合 BRDF 查找表和当前材质计算反射颜色。
                if (!environment.UseProceduralSky)
                {
                    environment.Asset->BindIrradiance(5);
                    environment.Asset->BindPrefilter(6);
                    m_ModelShader.SetFloat("u_MaxPrefilterLod", environment.Asset->MaxPrefilterLod());
                    m_ModelShader.SetMat4("u_WorldToEnvironment", worldToEnvironment);
                }
                m_ModelShader.SetFloat("u_EnvironmentIntensity", environment.Intensity);
            }
            // 实际灯数控制片元着色器的循环范围。每盏灯上传照明和阴影参数，
            // 之后不同实体共享这些本帧数据。
            m_ModelShader.SetInt("u_DirectionalCount", static_cast<int>(snapshot.DirectionalLights().size()));
            m_ModelShader.SetInt("u_PointCount", static_cast<int>(snapshot.PointLights().size()));
            m_ModelShader.SetInt("u_SpotCount", static_cast<int>(snapshot.SpotLights().size()));
            for (std::size_t i = 0; i < snapshot.SpotLights().size(); ++i)
            {
                const auto& light = snapshot.SpotLights()[i];
                const auto prefix = "u_SpotLights[" + std::to_string(i) + "].";
                m_ModelShader.SetVec3(prefix + "position", light.Position);
                m_ModelShader.SetVec3(prefix + "direction", light.Direction);
                m_ModelShader.SetVec3(prefix + "radiance", light.Radiance);
                m_ModelShader.SetFloat(prefix + "range", light.Range);
                // Shader 用方向点积与内外锥角余弦比较，在两个边界之间平滑衰减。
                m_ModelShader.SetFloat(prefix + "innerCos", std::cos(glm::radians(light.InnerAngleDegrees)));
                m_ModelShader.SetFloat(prefix + "outerCos", std::cos(glm::radians(light.OuterAngleDegrees)));
                uploadShadow(prefix, spots[i]);
            }
            for (std::size_t i = 0; i < snapshot.DirectionalLights().size(); ++i)
            {
                const auto& light = snapshot.DirectionalLights()[i];
                const auto prefix = "u_DirectionalLights[" + std::to_string(i) + "].";
                m_ModelShader.SetVec3(prefix + "direction", light.Direction);
                m_ModelShader.SetVec3(prefix + "diffuse", light.Diffuse);
                m_ModelShader.SetVec3(prefix + "specular", light.Specular);
                uploadShadow(prefix, directional[i]);
            }
            for (std::size_t i = 0; i < snapshot.PointLights().size(); ++i)
            {
                const auto& light = snapshot.PointLights()[i];
                const auto prefix = "u_PointLights[" + std::to_string(i) + "].";
                m_ModelShader.SetVec3(prefix + "position", light.Position);
                m_ModelShader.SetVec3(prefix + "radiance", light.Radiance);
                m_ModelShader.SetFloat(prefix + "range", light.Range);
                uploadShadow(prefix, points[i]);
            }

            // 最终绘制：按实体设置模型矩阵及拾取编号，再逐子网格绑定材质并提交索引绘制。
            // 同一模型的各个子网格可以用不同材质槽，实体的覆盖值由 BindMaterial 合并。
            for (const auto i : cameraItems)
            {
                const auto& item = snapshot.Items()[i];
                ProbeSelection probeSelection;
                float skyWeight = 1.0F;
                if (!probes.empty())
                {
                    const glm::vec3 center = (item.WorldBounds.Min + item.WorldBounds.Max) * 0.5F;
                    probeSelection = SelectReflectionProbes(probes, center);
                    skyWeight = std::max(0.0F, 1.0F - probeSelection.Weights[0] - probeSelection.Weights[1]);
                    m_ModelShader.SetVec3("u_ProbeWeights",
                        {probeSelection.Weights[0], probeSelection.Weights[1], skyWeight});
                    if (const auto* a = probeSelection.Probes[0])
                    {
                        a->Texture->Bind(11);
                        m_ModelShader.SetFloat("u_ProbeMaxLodA", a->Texture->MaxLod());
                    }
                    if (const auto* b = probeSelection.Probes[1])
                    {
                        b->Texture->Bind(12);
                        m_ModelShader.SetFloat("u_ProbeMaxLodB", b->Texture->MaxLod());
                    }
                }
                if (settings.InspectReflectionWeights == item.Entity)
                {
                    auto& weights = result.ReflectionWeights;
                    weights.Target = item.Entity;
                    weights.Local = probeSelection.Weights;
                    weights.Sky = skyWeight;
                    for (std::size_t slot = 0; slot < weights.Probes.size(); ++slot)
                        if (const auto* probe = probeSelection.Probes[slot]) weights.Probes[slot] = probe->Entity;
                }
                m_ModelShader.SetInt("pickIndex", settings.EnablePicking && !multisampled ? static_cast<int>(i) : -1);
                m_ModelShader.SetMat4("transform", item.WorldTransform);
                const auto& parts = item.Asset->Parts();
                visibility.ColorDraws += parts.size();
                for (std::size_t part = 0; part < parts.size(); ++part)
                {
                    BindModelPartPose(m_ModelShader, item, part);
                    BindMaterial(item.Asset->Materials()[parts[part].MaterialSlot], item.Overrides);
                    parts[part].Geometry->Draw();
                }
            }
            Shader::Unbind();
            // 结束场景颜色绘制，恢复调用前的绘制目标和视口。
            sceneColor.End();
        }
        catch (...)
        {
            // 绘制异常也要恢复原帧缓冲与 viewport，不能让后续 UI 写入离屏目标。
            Shader::Unbind();
            sceneColor.End();
            throw;
        }
        if (multisampled)
        {
            // 先清除并绘制单采样拾取，最后只解析颜色附件，避免重新清除 HDR 输出。
            RenderPicking(snapshot, target, cameraItems);
            multisampled->ResolveColorTo(target);
        }
        // 拾取映射与 target 中的整数编号一起消费，AO 编号则供当前帧的调试预览使用。
        return result;
    }

} // namespace MyEngine
