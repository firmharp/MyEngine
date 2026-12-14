// 文件职责：声明场景物理世界的创建、固定步长推进和模拟姿态回写接口。
// 通过私有实现隐藏 Jolt 类型，对外只依赖引擎场景与时间步长数据。

#pragma once

#include <MyEngine/Physics/PlayerController.h>

#include <memory>
#include <optional>

namespace MyEngine {

    class Scene;

    // 根据运行时场景创建刚体，推进模拟并将动态刚体位姿写回实体。
    class PhysicsWorld final
    {
    public:
        explicit PhysicsWorld(const Scene& scene);
        ~PhysicsWorld();

        PhysicsWorld(const PhysicsWorld&) = delete;
        PhysicsWorld& operator=(const PhysicsWorld&) = delete;

        void CreatePlayer(const PlayerSettings& settings);
        [[nodiscard]] std::optional<PlayerState> GetPlayerState() const;
        // 仅查询当前碰撞世界，无副作用。
        [[nodiscard]] std::optional<PlayerLandingPrediction> PredictPlayerLanding(float lookAheadSeconds) const;
        void Step(float fixedSeconds, const PlayerInput& input = {});
        void SyncTransforms(Scene& scene) const;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_Impl;
    };

} // namespace MyEngine
