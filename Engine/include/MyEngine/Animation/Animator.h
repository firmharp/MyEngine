// 文件职责：定义模型的骨架、动画片段及每个子网格的运行时蒙皮姿势。
#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <glm/gtc/quaternion.hpp>

namespace MyEngine {

    class Model;
    inline constexpr std::size_t MaxSkinJoints = 48;
    inline constexpr std::size_t NoAnimationNode = static_cast<std::size_t>(-1);

    struct LocalAnimationTransform
    {
        glm::vec3 Translation{0.0F};
        glm::quat Rotation{1.0F, 0.0F, 0.0F, 0.0F};
        glm::vec3 Scale{1.0F};
    };

    struct AnimationNode
    {
        std::size_t Parent = NoAnimationNode;
        glm::mat4 DefaultLocal{1.0F};
        LocalAnimationTransform DefaultTRS;
    };

    struct SkinJoint
    {
        std::size_t Node;
        glm::mat4 InverseBind;
    };

    template<typename T>
    struct AnimationKey
    {
        double Seconds;
        T Value;
    };

    struct AnimationTrack
    {
        std::size_t Node;
        std::vector<AnimationKey<glm::vec3>> Position;
        std::vector<AnimationKey<glm::quat>> Rotation;
        std::vector<AnimationKey<glm::vec3>> Scale;
    };

    struct AnimationClip
    {
        std::string Name;
        double Duration = 0.0;
        std::vector<AnimationTrack> Tracks;
    };

    struct ModelBounds
    {
        glm::vec3 Min;
        glm::vec3 Max;
    };

    struct ModelPartPose
    {
        glm::mat4 MeshToAsset{1.0F};
        std::vector<glm::mat4> JointMatrices;
    };

    struct AnimationPose
    {
        std::vector<ModelPartPose> Parts;
        ModelBounds Bounds;
    };

    // 按模型节点编号排列。空项表示使用资产原始的默认局部矩阵。
    using LocalAnimationPose = std::vector<std::optional<LocalAnimationTransform>>;

    struct AnimationTransition
    {
        std::size_t SourceClipIndex;
        double SourceSeconds;
        double Elapsed = 0.0;
        double Duration = 0.0;
        // 普通过渡继续播放旧片段；打断过渡时用当前混合姿势作为固定起点。
        std::shared_ptr<const LocalAnimationPose> InterruptedPose;
    };

    struct AnimationPlayback
    {
        std::shared_ptr<const Model> Asset;
        std::size_t ClipIndex = 0;
        double Seconds = 0.0;
        AnimationPose Pose;
        LocalAnimationPose LocalPose;
        std::optional<AnimationTransition> Transition;
    };

    [[nodiscard]] LocalAnimationPose SampleLocalPose(const Model& model, const AnimationClip* clip, double seconds);
    [[nodiscard]] LocalAnimationPose BlendLocalPoses(const Model& model, const LocalAnimationPose& source,
        LocalAnimationPose target, float alpha);
    [[nodiscard]] AnimationPose BuildAnimationPose(const Model& model, const LocalAnimationPose& localPose);

    // 默认姿势沿用资产的节点变换。片段姿势在指定时间采样，由调用方控制循环。
    [[nodiscard]] AnimationPose EvaluatePose(const Model& model, const AnimationClip* clip = nullptr,
        double seconds = 0.0);

} // namespace MyEngine
