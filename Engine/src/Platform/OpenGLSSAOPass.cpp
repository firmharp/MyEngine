// 文件职责：执行相机深度和法线预绘制、半球采样 SSAO 和深度感知滤波。

#include <MyEngine/Renderer/SSAOPass.h>
#include <MyEngine/Renderer/RenderSnapshot.h>
#include <MyEngine/Renderer/Model.h>
#include "OpenGLFullscreenState.h"
#include "../Renderer/DrawModelPart.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>
#include <utility>

namespace MyEngine {
namespace {

    // 其余绘制状态由外层 FullscreenState 管理。
    class DepthPrepassScope final
    {
    public:
        explicit DepthPrepassScope(Framebuffer& target) : m_Target(target)
        {
            glGetIntegerv(GL_DEPTH_FUNC, &m_DepthFunction);
            glGetBooleanv(GL_DEPTH_WRITEMASK, &m_DepthWrite);
            glGetDoublev(GL_DEPTH_RANGE, m_DepthRange);
            m_PolygonOffset = glIsEnabled(GL_POLYGON_OFFSET_FILL);
            glDisable(GL_POLYGON_OFFSET_FILL);
            glDepthFunc(GL_LESS);
            glDepthMask(GL_TRUE);
            glDepthRange(0.0, 1.0);
            glEnable(GL_DEPTH_TEST);
            m_Target.Begin({0.0F, 0.0F, 0.0F, 0.0F});
        }

        ~DepthPrepassScope()
        {
            m_Target.End();
            glDisable(GL_DEPTH_TEST);
            glDepthFunc(static_cast<GLenum>(m_DepthFunction));
            glDepthMask(m_DepthWrite);
            glDepthRange(m_DepthRange[0], m_DepthRange[1]);
            if (m_PolygonOffset)
                glEnable(GL_POLYGON_OFFSET_FILL);
        }

        DepthPrepassScope(const DepthPrepassScope&) = delete;
        DepthPrepassScope& operator=(const DepthPrepassScope&) = delete;

    private:
        Framebuffer& m_Target;
        GLint m_DepthFunction = GL_LESS;
        GLboolean m_DepthWrite = GL_TRUE;
        GLboolean m_PolygonOffset = GL_FALSE;
        GLdouble m_DepthRange[2]{};
    };

} // namespace

    SSAOPass::SSAOPass(const std::filesystem::path& shaders)
        : m_Geometry(shaders / "ssao_geometry.vert", shaders / "ssao_geometry.frag"),
          m_Evaluate(shaders / "tonemap.vert", shaders / "ssao.frag"),
          m_Blur(shaders / "tonemap.vert", shaders / "ssao_blur.frag")
    {
        const FullscreenState state;
        m_Evaluate.Bind();
        // 沿高度分层，按黄金角分散方位。半径向近处偏置，便于捕捉接触遮蔽。
        constexpr int SampleCount = 32; // 与 ssao.frag 一致。
        constexpr float GoldenAngle = 2.39996323F;
        std::mt19937 random(42);
        std::uniform_real_distribution<float> unit(0.0F, 1.0F);
        for (int i = 0; i < SampleCount; ++i)
        {
            const float u = (static_cast<float>(i) + 0.5F) / SampleCount;
            const float phi = GoldenAngle * static_cast<float>(i);
            const float diskRadius = std::sqrt(u);
            const float distance = unit(random);
            const glm::vec3 direction(diskRadius * std::cos(phi), diskRadius * std::sin(phi), std::sqrt(1.0F - u));
            m_Evaluate.SetVec3("u_Samples[" + std::to_string(i) + "]",
                direction * (0.1F + 0.9F * distance * distance));
        }

        glGenVertexArrays(1, &m_VertexArray);
        if (!m_VertexArray)
            throw std::runtime_error("Cannot create SSAO vertex array");
    }

    SSAOPass::~SSAOPass()
    {
        glDeleteVertexArrays(1, &m_VertexArray);
    }

    void SSAOPass::Resize(int width, int height)
    {
        if (m_DepthNormals && m_DepthNormals->Width() == width && m_DepthNormals->Height() == height)
            return;

        constexpr FramebufferOptions geometryOptions{
            .ColorFormat = FramebufferColorFormat::RGBA16F, .EnablePicking = false, .SampleableDepth = true};
        constexpr FramebufferOptions aoOptions{.EnablePicking = false, .EnableDepth = false};
        auto geometry = std::make_unique<Framebuffer>(width, height, geometryOptions);
        auto raw = std::make_unique<Framebuffer>(width, height, aoOptions);
        auto filtered = std::make_unique<Framebuffer>(width, height, aoOptions);
        m_DepthNormals = std::move(geometry);
        m_RawAO = std::move(raw);
        m_FilteredAO = std::move(filtered);
    }

    const Framebuffer& SSAOPass::Render(const RenderSnapshot& snapshot, int width, int height,
        std::span<const std::size_t> visibleItems)
    {
        const auto& settings = snapshot.Settings().SSAO;
        const auto& camera = snapshot.Camera();
        const float determinant = glm::determinant(camera.Projection);
        if (!std::isfinite(settings.Radius) || settings.Radius <= 0.0F ||
            !std::isfinite(settings.Bias) || settings.Bias < 0.0F ||
            !std::isfinite(settings.Strength) || settings.Strength < 0.0F ||
            !std::isfinite(determinant) || determinant == 0.0F)
            throw std::invalid_argument("SSAO needs valid sampling settings and an invertible projection");

        Resize(width, height);
        const FullscreenState state(true);
        {
            const DepthPrepassScope prepass(*m_DepthNormals);
            m_Geometry.Bind();
            m_Geometry.SetMat4("viewMatrix", camera.View);
            m_Geometry.SetMat4("projectionMatrix", camera.Projection);
            for (const auto index : visibleItems)
            {
                const auto& item = snapshot.Items()[index];
                m_Geometry.SetMat4("transform", item.WorldTransform);
                const auto& parts = item.Asset->Parts();
                for (std::size_t part = 0; part < parts.size(); ++part)
                {
                    BindModelPartPose(m_Geometry, item, part);
                    parts[part].Geometry->Draw();
                }
            }
        }

        const glm::mat4 inverseProjection = glm::inverse(camera.Projection);
        m_Evaluate.Bind();
        m_Evaluate.SetInt("u_Depth", 0);
        m_Evaluate.SetInt("u_Normals", 1);
        m_Evaluate.SetMat4("u_Projection", camera.Projection);
        m_Evaluate.SetMat4("u_InverseProjection", inverseProjection);
        m_Evaluate.SetFloat("u_Radius", settings.Radius);
        m_Evaluate.SetFloat("u_Bias", settings.Bias);
        m_Evaluate.SetFloat("u_Strength", settings.Strength);
        FullscreenState::BindTexture(0, m_DepthNormals->DepthTextureID());
        FullscreenState::BindTexture(1, m_DepthNormals->ColorTextureID());
        FullscreenState::Draw(*m_RawAO, m_VertexArray);

        m_Blur.Bind();
        m_Blur.SetInt("u_Depth", 0);
        m_Blur.SetInt("u_RawAO", 1);
        m_Blur.SetMat4("u_InverseProjection", inverseProjection);
        m_Blur.SetFloat("u_DepthSigma", std::max(settings.Radius * 0.12F, 0.001F));
        FullscreenState::BindTexture(1, m_RawAO->ColorTextureID());
        FullscreenState::Draw(*m_FilteredAO, m_VertexArray);
        return *m_FilteredAO;
    }

} // namespace MyEngine
