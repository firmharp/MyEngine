// 文件职责：预计算 HDR 环境光，并绘制 HDR 或程序天空，统一上传天空与雾的参数。

#include <MyEngine/Renderer/EnvironmentLighting.h>
#include <MyEngine/Renderer/RenderSnapshot.h>
#include <MyEngine/Renderer/Framebuffer.h>

#include <glad/gl.h>
#include <stb_image.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <stdexcept>

namespace MyEngine {
namespace {

constexpr int EnvironmentSize = 512;
constexpr int IrradianceSize = 32;
constexpr int PrefilterSize = 128;
constexpr int PrefilterLevels = 8;
constexpr int LutSize = 256;

void BindTexture(GLenum target, GLuint texture, unsigned int slot)
{
    glActiveTexture(GL_TEXTURE0 + slot);
    glBindTexture(target, texture);
}

struct Texture
{
    GLuint ID = 0;
    Texture() { glGenTextures(1, &ID); }
    ~Texture() { glDeleteTextures(1, &ID); }
};

struct BakeTarget
{
    GLuint ID = 0;
    BakeTarget()
    {
        glGenFramebuffers(1, &ID);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, ID);
    }
    ~BakeTarget() { glDeleteFramebuffers(1, &ID); }

    void Attach(GLenum target, GLuint texture, int mip, int size)
    {
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, target, texture, mip);
        if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("Cannot attach IBL bake texture");
        glViewport(0, 0, size, size);
    }
};

// 预计算可能从 ImGui 或其他绘制流程发起，离开时恢复调用方的状态。
class BakeState
{
public:
    BakeState()
    {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &m_Framebuffer);
        glGetIntegerv(GL_VIEWPORT, m_Viewport.data());
        glGetIntegerv(GL_CURRENT_PROGRAM, &m_Program);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &m_VertexArray);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &m_ActiveTexture);
        glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &m_UnpackBuffer);
        glGetBooleani_v(GL_COLOR_WRITEMASK, 0, m_ColorMask.data());
        glGetIntegerv(GL_POLYGON_MODE, m_PolygonMode.data());
        glGetIntegerv(GL_DEPTH_FUNC, &m_DepthFunction);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &m_DepthMask);

        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &m_Texture2D);
        glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &m_Cubemap);
        glGetIntegerv(GL_SAMPLER_BINDING, &m_Sampler);
        glBindSampler(0, 0);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &m_UnpackAlignment);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        for (std::size_t i = 0; i < UnpackParameters.size(); ++i)
        {
            glGetIntegerv(UnpackParameters[i], &m_Unpack[i]);
            glPixelStorei(UnpackParameters[i], 0);
        }
        glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        for (std::size_t i = 0; i < Caps.size(); ++i)
        {
            m_Enabled[i] = glIsEnabled(Caps[i]);
            glDisable(Caps[i]);
        }
        m_Seamless = glIsEnabled(GL_TEXTURE_CUBE_MAP_SEAMLESS);
        glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    }

    ~BakeState()
    {
        if (!m_Seamless)
            glDisable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
        for (std::size_t i = 0; i < Caps.size(); ++i)
            m_Enabled[i] ? glEnable(Caps[i]) : glDisable(Caps[i]);

        glDepthFunc(m_DepthFunction);
        glDepthMask(m_DepthMask);
        glPolygonMode(GL_FRONT_AND_BACK, m_PolygonMode[0]);
        glColorMaski(0, m_ColorMask[0], m_ColorMask[1], m_ColorMask[2], m_ColorMask[3]);
        for (std::size_t i = 0; i < UnpackParameters.size(); ++i)
            glPixelStorei(UnpackParameters[i], m_Unpack[i]);
        glPixelStorei(GL_UNPACK_ALIGNMENT, m_UnpackAlignment);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, m_UnpackBuffer);
        glBindSampler(0, m_Sampler);
        glBindTexture(GL_TEXTURE_2D, m_Texture2D);
        glBindTexture(GL_TEXTURE_CUBE_MAP, m_Cubemap);
        glActiveTexture(m_ActiveTexture);
        glBindVertexArray(m_VertexArray);
        glUseProgram(m_Program);
        glViewport(m_Viewport[0], m_Viewport[1], m_Viewport[2], m_Viewport[3]);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_Framebuffer);
    }

private:
    static constexpr std::array<GLenum, 6> Caps{
        GL_DEPTH_TEST, GL_BLEND, GL_CULL_FACE, GL_SCISSOR_TEST, GL_STENCIL_TEST, GL_RASTERIZER_DISCARD};
    static constexpr std::array<GLenum, 4> UnpackParameters{
        GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS, GL_UNPACK_SWAP_BYTES};
    std::array<GLboolean, Caps.size()> m_Enabled{};
    std::array<GLint, UnpackParameters.size()> m_Unpack{};
    std::array<GLboolean, 4> m_ColorMask{};
    std::array<GLint, 4> m_Viewport{};
    std::array<GLint, 2> m_PolygonMode{};
    GLboolean m_Seamless = GL_FALSE;
    GLboolean m_DepthMask = GL_TRUE;
    GLint m_DepthFunction = GL_LESS;
    GLint m_Framebuffer = 0, m_Program = 0, m_VertexArray = 0;
    GLint m_UnpackAlignment = 4;
    GLint m_ActiveTexture = GL_TEXTURE0, m_Texture2D = 0, m_Cubemap = 0, m_Sampler = 0, m_UnpackBuffer = 0;
};

void AllocateCubemap(GLuint& id, int size, int levels)
{
    if (!id) glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_CUBE_MAP, id);
    for (int mip = 0; mip < levels; ++mip)
    {
        const int extent = std::max(1, size >> mip);
        for (int face = 0; face < 6; ++face)
            glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, mip, GL_RGB16F,
                extent, extent, 0, GL_RGB, GL_FLOAT, nullptr);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER,
        levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, levels - 1);
}

void GenerateSourceMips(GLuint texture, int size)
{
    BindTexture(GL_TEXTURE_CUBE_MAP, texture, 0);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, std::bit_width(static_cast<unsigned int>(size)) - 1);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
}

void DrawFaces(BakeTarget& target, Shader& shader, GLuint map, int mip, int extent)
{
    for (int face = 0; face < 6; ++face)
    {
        target.Attach(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, map, mip, extent);
        shader.SetInt("u_Face", face);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
}

void ClampTexture2D()
{
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

} // namespace

EnvironmentLighting::~EnvironmentLighting()
{
    const GLuint textures[]{m_Environment, m_Irradiance, m_Prefilter};
    glDeleteTextures(3, textures);
}

void EnvironmentLighting::BindIrradiance(unsigned int slot) const
{
    BindTexture(GL_TEXTURE_CUBE_MAP, m_Irradiance, slot);
}

void EnvironmentLighting::BindPrefilter(unsigned int slot) const
{
    BindTexture(GL_TEXTURE_CUBE_MAP, m_Prefilter, slot);
}

float EnvironmentLighting::MaxPrefilterLod() const
{
    return static_cast<float>(PrefilterLevels - 1);
}

ReflectionProbeTexture::~ReflectionProbeTexture()
{
    glDeleteTextures(1, &m_Texture);
}

void ReflectionProbeTexture::Bind(unsigned int slot) const
{
    BindTexture(GL_TEXTURE_CUBE_MAP, m_Texture, slot);
}

float ReflectionProbeTexture::MaxLod() const
{
    return static_cast<float>(PrefilterLevels - 1);
}

EnvironmentPass::EnvironmentPass(const std::filesystem::path& shaders)
    : m_Convert(shaders / "ibl_fullscreen.vert", shaders / "ibl_equirect.frag"),
      m_Integrate(shaders / "ibl_fullscreen.vert", shaders / "ibl_integrate.frag"),
      m_Sky(shaders / "ibl_fullscreen.vert", shaders / "ibl_sky.frag")
{
    BakeState state;
    BakeTarget target;
    Texture lut;
    glBindTexture(GL_TEXTURE_2D, lut.ID);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, LutSize, LutSize, 0, GL_RG, GL_FLOAT, nullptr);
    ClampTexture2D();
    target.Attach(GL_TEXTURE_2D, lut.ID, 0, LutSize);
    m_Integrate.Bind();
    m_Integrate.SetInt("u_Pass", 2);
    glGenVertexArrays(1, &m_Triangle);
    if (!m_Triangle)
        throw std::runtime_error("Cannot create IBL fullscreen triangle");
    glBindVertexArray(m_Triangle);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    m_BrdfLut = lut.ID;
    lut.ID = 0;
}

EnvironmentPass::~EnvironmentPass()
{
    glDeleteVertexArrays(1, &m_Triangle);
    glDeleteTextures(1, &m_BrdfLut);
}

std::shared_ptr<const EnvironmentLighting> EnvironmentPass::Bake(const std::filesystem::path& source)
{
    const auto utf8 = source.u8string();
    const std::string label(utf8.begin(), utf8.end());
    std::FILE* file = nullptr;
#ifdef _WIN32
    _wfopen_s(&file, source.c_str(), L"rb");
#else
    file = std::fopen(source.c_str(), "rb");
#endif
    const std::unique_ptr<std::FILE, decltype(&std::fclose)> input(file, &std::fclose);
    if (!input || !stbi_is_hdr_from_file(input.get()))
        throw std::runtime_error("Cannot open Radiance HDR panorama: " + label);

    int width = 0, height = 0, channels = 0;
    const std::unique_ptr<float, decltype(&stbi_image_free)> pixels(
        stbi_loadf_from_file(input.get(), &width, &height, &channels, STBI_rgb), &stbi_image_free);
    GLint maxSize = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
    if (!pixels || height <= 0 || width <= 0 || width > maxSize || height > maxSize)
        throw std::runtime_error("Could not decode HDR panorama or unsupported dimensions: " + label);

    BakeState state;
    BakeTarget target;
    Texture panorama;
    glBindTexture(GL_TEXTURE_2D, panorama.ID);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB32F, width, height, 0, GL_RGB, GL_FLOAT, pixels.get());
    GLint uploadedWidth = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &uploadedWidth);
    if (uploadedWidth != width)
        throw std::runtime_error("Could not upload HDR panorama: " + label);
    ClampTexture2D();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glBindVertexArray(m_Triangle);

    auto environment = std::shared_ptr<EnvironmentLighting>(new EnvironmentLighting);
    AllocateCubemap(environment->m_Environment, EnvironmentSize, 1);
    m_Convert.Bind();
    m_Convert.SetInt("u_Panorama", 0);
    DrawFaces(target, m_Convert, environment->m_Environment, 0, EnvironmentSize);

    // 源图的普通 mip 用于减少高亮点带来的采样噪点。
    GenerateSourceMips(environment->m_Environment, EnvironmentSize);

    AllocateCubemap(environment->m_Irradiance, IrradianceSize, 1);
    glBindTexture(GL_TEXTURE_CUBE_MAP, environment->m_Environment);
    m_Integrate.Bind();
    m_Integrate.SetInt("u_Environment", 0);
    m_Integrate.SetFloat("u_SourceSize", static_cast<float>(EnvironmentSize));
    m_Integrate.SetInt("u_Pass", 0);
    DrawFaces(target, m_Integrate, environment->m_Irradiance, 0, IrradianceSize);

    PrefilterCubemap(environment->m_Environment, EnvironmentSize, environment->m_Prefilter);
    return environment;
}

void EnvironmentPass::PrefilterCubemap(unsigned int source, int sourceSize, unsigned int& destination)
{
    BakeTarget target;
    glActiveTexture(GL_TEXTURE0);
    AllocateCubemap(destination, PrefilterSize, PrefilterLevels);
    BindTexture(GL_TEXTURE_CUBE_MAP, source, 0);
    glBindVertexArray(m_Triangle);
    m_Integrate.Bind();
    m_Integrate.SetInt("u_Environment", 0);
    m_Integrate.SetFloat("u_SourceSize", static_cast<float>(sourceSize));
    m_Integrate.SetInt("u_Pass", 1);
    for (int mip = 0; mip < PrefilterLevels; ++mip)
    {
        m_Integrate.SetFloat("u_Roughness", static_cast<float>(mip) / (PrefilterLevels - 1));
        DrawFaces(target, m_Integrate, destination, mip, PrefilterSize >> mip);
    }
}

std::shared_ptr<const ReflectionProbeTexture> EnvironmentPass::BakeProbe(
    const std::function<void(Framebuffer&, int)>& renderFace)
{
    const BakeState state;
    constexpr int captureSize = PrefilterSize;
    Texture source;
    AllocateCubemap(source.ID, captureSize, 1);
    Framebuffer capture(captureSize, captureSize,
        {.ColorFormat = FramebufferColorFormat::RGBA16F, .EnablePicking = false});
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    for (int face = 0; face < 6; ++face)
    {
        renderFace(capture, face);
        capture.CopyColorToCubemapFace(source.ID, face);
    }
    glDisable(GL_DEPTH_TEST);
    GenerateSourceMips(source.ID, captureSize);
    auto result = std::shared_ptr<ReflectionProbeTexture>(new ReflectionProbeTexture);
    PrefilterCubemap(source.ID, captureSize, result->m_Texture);
    return result;
}

void EnvironmentPass::BindBrdfLut(unsigned int slot) const
{
    BindTexture(GL_TEXTURE_2D, m_BrdfLut, slot);
}

void UploadAtmosphere(const Shader& shader, const SceneEnvironment& environment, const ProceduralSkyData& sky)
{
    const auto& fog = environment.Fog;
    const float density = fog.Enabled ? fog.Density : 0.0F;
    shader.SetFloat("u_FogDensity", density);
    if (density > 0.0F)
    {
        const auto fogColor = fog.MatchProceduralSky && environment.UseProceduralSky
            ? sky.Horizon * environment.Intensity : fog.Color;
        shader.SetVec3("u_FogColor", fogColor);
        shader.SetFloat("u_FogStart", fog.StartDistance);
        shader.SetFloat("u_FogBaseHeight", fog.BaseHeight);
        shader.SetFloat("u_FogHeightFalloff", fog.HeightFalloff);
    }
    shader.SetInt("u_ProceduralSky", environment.UseProceduralSky ? 1 : 0);
    if (environment.UseProceduralSky)
    {
        shader.SetVec3("u_SkyZenith", sky.Zenith);
        shader.SetVec3("u_SkyHorizon", sky.Horizon);
        shader.SetVec3("u_SkyGround", sky.Ground);
    }
}

void EnvironmentPass::DrawSky(const SceneEnvironment& environment, const ProceduralSkyData& sky,
    const RenderCamera& camera, const glm::mat4& worldToEnvironment) const
{
    // 先铺满 HDR 背景，不写深度。之后的模型绘制同时覆盖颜色和拾取编号。
    const bool depth = glIsEnabled(GL_DEPTH_TEST);
    const bool cull = glIsEnabled(GL_CULL_FACE);
    const bool blend = glIsEnabled(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    GLint previousVertexArray = 0;
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previousVertexArray);
    m_Sky.Bind();
    m_Sky.SetInt("u_Environment", 8);
    // 视线由相机旋转和投影重建，天空本身始终没有平移视差。
    const glm::mat4 viewRotation{glm::mat3(camera.View)};
    const glm::mat4 inverseViewProjection = glm::inverse(camera.Projection * viewRotation);
    m_Sky.SetMat4("u_InverseViewProjection", inverseViewProjection);
    m_Sky.SetMat4("u_WorldToEnvironment", worldToEnvironment);
    m_Sky.SetFloat("u_Intensity", environment.Intensity);
    m_Sky.SetVec3("u_CameraPosition", camera.Position);
    UploadAtmosphere(m_Sky, environment, sky);
    if (environment.UseProceduralSky)
    {
        m_Sky.SetVec3("u_SunDirection", sky.Direction);
        m_Sky.SetVec3("u_SunColor", sky.Sun);
    }
    else
        BindTexture(GL_TEXTURE_CUBE_MAP, environment.Asset->m_Environment, 8);
    glBindVertexArray(m_Triangle);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(previousVertexArray);
    if (depth) glEnable(GL_DEPTH_TEST);
    if (cull) glEnable(GL_CULL_FACE);
    if (blend) glEnable(GL_BLEND);
}

} // namespace MyEngine
