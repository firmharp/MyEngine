// 文件职责：定义胶囊角色的配置、输入意图和运行时状态，不依赖具体物理库。

#pragma once

#include <glm/glm.hpp>

namespace MyEngine {

    struct PlayerSettings
    {
        glm::vec3 SpawnFeet{0.0F};
        float Height = 1.80F;
        float Radius = 0.32F;
        float WalkSpeed = 4.0F;
        float JumpSpeed = 5.0F;
        float MaxSlopeDegrees = 45.0F;
        float StepHeight = 0.30F;
        float FloorSnap = 0.20F;
        float PushForce = 400.0F;
        float RunSpeed = 6.5F;
    };

    struct PlayerInput
    {
        glm::vec3 MoveDirection{0.0F}; // 世界空间水平移动意图，最大长度为 1。
        bool JumpPressed = false; // 一次按下事件。
        bool RunHeld = false;
    };

    struct PlayerState
    {
        glm::vec3 Feet{0.0F};
        bool Grounded = false;
        // 仅在本物理步由离地转为接地时报告，单位 m/s。
        float LandingImpactSpeed = 0.0F;
    };

    struct PlayerLandingPrediction
    {
        float Seconds;
        float DownwardSpeed;
    };

} // namespace MyEngine
