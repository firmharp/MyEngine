// 文件职责：用 Jolt 管理盒刚体、地形高度场和虚拟胶囊角色，并配置碰撞层。
// 使用单线程任务系统推进物理，随后将动态刚体姿态回写到场景实体，处理碰撞体局部偏移。

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>

#include <MyEngine/Physics/PhysicsWorld.h>
#include <MyEngine/Scene/Scene.h>

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/euler_angles.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

namespace MyEngine {
namespace {

constexpr JPH::ObjectLayer StaticLayer = 0;
constexpr JPH::ObjectLayer DynamicLayer = 1;
constexpr unsigned int LayerCount = 2;
constexpr unsigned int MaxBodies = 1024;

class JoltRegistration
{
public:
    JoltRegistration()
    {
        // 当前编辑器同时只运行一个物理世界，Jolt 类型注册是进程级状态。
        if (JPH::Factory::sInstance)
            throw std::logic_error("A Jolt world is already active");
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    }

    ~JoltRegistration()
    {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
};

bool IsFinite(const glm::vec3& value)
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

class LandingCastCollector final : public JPH::CastShapeCollector
{
public:
    LandingCastCollector(const JPH::CharacterVirtual& character, JPH::RVec3Arg baseOffset,
        JPH::Vec3Arg displacement)
        : m_Character(character), m_BaseOffset(baseOffset), m_Displacement(displacement)
    {}

    void OnBody(const JPH::Body& body) override { m_Sensor = body.IsSensor(); }

    void AddHit(const JPH::ShapeCastResult& hit) override
    {
        if (m_Sensor || hit.mIsBackFaceHit || hit.mFraction < 0.0F || hit.mFraction > 1.0F)
            return;
        const auto normal = GetContext()->GetWorldSpaceSurfaceNormal(hit.mSubShapeID2,
            m_BaseOffset + hit.mContactPointOn2);
        // 用表面法线筛选，避免把墙和陡坡当作落脚点。
        if (m_Character.IsSlopeTooSteep(normal) || normal.Dot(m_Displacement) >= -1e-6F)
            return;
        if (!Fraction || hit.mFraction < *Fraction)
        {
            Fraction = hit.mFraction;
            UpdateEarlyOutFraction(hit.mFraction);
        }
    }

    std::optional<float> Fraction;

private:
    const JPH::CharacterVirtual& m_Character;
    JPH::RVec3 m_BaseOffset;
    JPH::Vec3 m_Displacement;
    bool m_Sensor = false;
};

} // namespace

struct PhysicsWorld::Impl
{
    struct Binding
    {
        EntityID Entity;
        JPH::BodyID Body;
        glm::vec3 LocalOffset;
        bool Dynamic;
    };

    // 注册对象先构造、最后销毁。过滤器也必须比 PhysicsSystem 活得久。
    JoltRegistration Registration;
    JPH::TempAllocatorImpl TempAllocator{16 * 1024 * 1024};
    JPH::JobSystemSingleThreaded Jobs{JPH::cMaxPhysicsJobs};
    JPH::BroadPhaseLayerInterfaceTable BroadPhase{LayerCount, LayerCount};
    JPH::ObjectLayerPairFilterTable Pairs{LayerCount};
    std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable> BroadPhaseFilter;
    JPH::PhysicsSystem System;
    std::vector<Binding> Bindings;
    PlayerSettings PlayerConfig;
    std::unique_ptr<JPH::CharacterVirtual> Player;
    JPH::Vec3 PlayerHorizontalVelocity = JPH::Vec3::sZero();
    float PlayerLandingImpactSpeed = 0.0F;

    Impl()
    {
        BroadPhase.MapObjectToBroadPhaseLayer(StaticLayer, JPH::BroadPhaseLayer(0));
        BroadPhase.MapObjectToBroadPhaseLayer(DynamicLayer, JPH::BroadPhaseLayer(1));
        Pairs.EnableCollision(StaticLayer, DynamicLayer);
        Pairs.EnableCollision(DynamicLayer, DynamicLayer);
        BroadPhaseFilter = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(
            BroadPhase, LayerCount, Pairs, LayerCount);
        System.Init(MaxBodies, 0, 4096, 4096, BroadPhase, *BroadPhaseFilter, Pairs);
        System.SetGravity(JPH::Vec3(0.0F, -9.81F, 0.0F));
    }

    ~Impl()
    {
        Player.reset();
        auto& bodies = System.GetBodyInterface();
        for (const auto& binding : Bindings)
        {
            bodies.RemoveBody(binding.Body);
            bodies.DestroyBody(binding.Body);
        }
    }

    void AddBinding(EntityID entity, const std::string& name, const JPH::BodyCreationSettings& settings,
        const glm::vec3& localOffset)
    {
        const bool dynamic = settings.mMotionType == JPH::EMotionType::Dynamic;
        const auto body = System.GetBodyInterface().CreateAndAddBody(settings,
            dynamic ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
        if (body.IsInvalid())
            throw std::runtime_error("Cannot create rigid body on entity: " + name);

        Bindings.push_back({entity, body, localOffset, dynamic});
    }

    void AddBoxBody(const Entity& entity)
    {
        const auto& physics = *entity.BoxPhysics;
        const auto& transform = entity.Transform;
        const glm::vec3 half = physics.Collider.HalfExtents * glm::abs(transform.Scale);
        const glm::vec3 offset = physics.Collider.Offset * transform.Scale;
        if (!physics.IsValid() || !IsFinite(half) || !IsFinite(offset) ||
            !IsFinite(transform.Position) || !IsFinite(transform.RotationDegrees) ||
            glm::any(glm::lessThanEqual(half, glm::vec3(0.0F))))
        {
            throw std::runtime_error("Invalid box physics on entity: " + entity.Name);
        }

        auto pose = transform;
        pose.Scale = glm::vec3(1.0F);
        const auto rotation = glm::normalize(glm::quat_cast(glm::mat3(pose.Matrix())));
        const glm::vec3 position = transform.Position + rotation * offset;
        if (!IsFinite(position))
            throw std::runtime_error("Invalid collider position on entity: " + entity.Name);

        const float radius = std::min(JPH::cDefaultConvexRadius,
            0.5F * std::min({half.x, half.y, half.z}));
        const JPH::BoxShapeSettings shapeSettings(JPH::Vec3(half.x, half.y, half.z), radius);
        const auto shape = shapeSettings.Create();
        if (shape.HasError())
            throw std::runtime_error("Cannot create collider on entity: " + entity.Name);

        const bool dynamic = physics.Body.Type == RigidBodyType::Dynamic;
        JPH::BodyCreationSettings settings(
            shape.Get().GetPtr(),
            JPH::RVec3(position.x, position.y, position.z),
            JPH::Quat(rotation.x, rotation.y, rotation.z, rotation.w),
            dynamic ? JPH::EMotionType::Dynamic : JPH::EMotionType::Static,
            dynamic ? DynamicLayer : StaticLayer);
        settings.mFriction = physics.Body.Friction;
        settings.mRestitution = physics.Body.Restitution;
        if (dynamic && physics.Body.MassKg > 0.0F)
        {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = physics.Body.MassKg;
        }
        AddBinding(entity.ID, entity.Name, settings, offset);
    }

    void AddTerrainBody(const Entity& entity)
    {
        const auto& terrain = *entity.Terrain;
        const auto& transform = entity.Transform;
        const glm::vec3 scale = transform.Scale *
            glm::vec3(terrain.Settings.CellSize, 1.0F, terrain.Settings.CellSize);
        if (!terrain.Heights || !terrain.Settings.IsValid() || !IsFinite(transform.Position) ||
            !IsFinite(transform.RotationDegrees) || !IsFinite(scale) ||
            glm::any(glm::lessThanEqual(scale, glm::vec3(0.0F))))
            throw std::runtime_error("Invalid terrain collision transform on entity: " + entity.Name +
                ". Terrain collision requires positive scale.");

        const auto& heights = *terrain.Heights;
        // Jolt 要求方形采样阵列，默认块大小 2，至少需要 4×4。
        // 矩形或很小的图片用无碰撞采样补齐，不在可见地形外生成地面。
        const int side = std::max({heights.Width, heights.Depth, 4});
        std::vector<float> samples(static_cast<std::size_t>(side) * side,
            JPH::HeightFieldShapeConstants::cNoCollisionValue);
        for (int z = 0; z < heights.Depth; ++z)
        {
            for (int x = 0; x < heights.Width; ++x)
            {
                // HeightScale 可以为 0，此时采样本身为 0，Jolt 的 Y 缩放仍为正。
                samples[z * side + x] = heights.Values[z * heights.Width + x] * terrain.Settings.HeightScale;
            }
        }

        const JPH::HeightFieldShapeSettings shapeSettings(samples.data(), JPH::Vec3::sZero(),
            JPH::Vec3(scale.x, scale.y, scale.z), static_cast<JPH::uint32>(side));
        const auto shape = shapeSettings.Create();
        if (shape.HasError())
            throw std::runtime_error("Cannot create height field on entity: " + entity.Name +
                ". " + shape.GetError().c_str());

        auto pose = transform;
        pose.Scale = glm::vec3(1.0F);
        const auto rotation = glm::normalize(glm::quat_cast(glm::mat3(pose.Matrix())));
        const auto& position = transform.Position;
        const JPH::BodyCreationSettings settings(shape.Get().GetPtr(),
            JPH::RVec3(position.x, position.y, position.z),
            JPH::Quat(rotation.x, rotation.y, rotation.z, rotation.w), JPH::EMotionType::Static, StaticLayer);
        AddBinding(entity.ID, entity.Name, settings, glm::vec3(0.0F));
    }
};

PhysicsWorld::PhysicsWorld(const Scene& scene)
    : m_Impl(std::make_unique<Impl>())
{
    const auto count = std::count_if(scene.Entities().begin(), scene.Entities().end(),
        [](const Entity& entity) { return entity.HasPhysics(); });
    if (count > MaxBodies)
        throw std::runtime_error("Too many rigid bodies");

    m_Impl->Bindings.reserve(static_cast<std::size_t>(count));
    for (const auto& entity : scene.Entities())
    {
        if (entity.BoxPhysics)
            m_Impl->AddBoxBody(entity);
        else if (entity.Terrain && entity.Terrain->Settings.EnableCollision)
            m_Impl->AddTerrainBody(entity);
    }
    m_Impl->System.OptimizeBroadPhase();
}

PhysicsWorld::~PhysicsWorld() = default;

void PhysicsWorld::CreatePlayer(const PlayerSettings& settings)
{
    if (m_Impl->Player)
        throw std::logic_error("A player is already active in the physics world");
    const auto nonnegative = [](float value) { return std::isfinite(value) && value >= 0.0F; };
    if (!IsFinite(settings.SpawnFeet) || !std::isfinite(settings.Height) ||
        !nonnegative(settings.Radius) || settings.Radius <= 0.0F || settings.Height * 0.5F <= settings.Radius ||
        !nonnegative(settings.WalkSpeed) || !nonnegative(settings.JumpSpeed) ||
        !nonnegative(settings.RunSpeed) || settings.RunSpeed < settings.WalkSpeed ||
        !std::isfinite(settings.MaxSlopeDegrees) || settings.MaxSlopeDegrees <= 0.0F || settings.MaxSlopeDegrees >= 90.0F ||
        !nonnegative(settings.StepHeight) || !nonnegative(settings.FloorSnap) || !nonnegative(settings.PushForce))
        throw std::invalid_argument("Invalid player capsule or movement settings");

    const float halfHeight = settings.Height * 0.5F;
    const JPH::RefConst<JPH::Shape> capsule = new JPH::CapsuleShape(halfHeight - settings.Radius, settings.Radius);
    JPH::CharacterVirtualSettings character;
    // 抬高形状中心，让角色位置表示胶囊脚底。
    character.mShape = new JPH::RotatedTranslatedShape(
        JPH::Vec3(0.0F, halfHeight, 0.0F), JPH::Quat::sIdentity(), capsule.GetPtr());
    character.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -settings.Radius);
    character.mMaxSlopeAngle = JPH::DegreesToRadians(settings.MaxSlopeDegrees);
    character.mMaxStrength = settings.PushForce;

    const auto& spawn = settings.SpawnFeet;
    auto player = std::make_unique<JPH::CharacterVirtual>(&character, JPH::RVec3(spawn.x, spawn.y, spawn.z),
        JPH::Quat::sIdentity(), &m_Impl->System);
    // 角色使用动态层的查询规则，因此能测试静态地面、地形和动态道具。
    player->RefreshContacts(m_Impl->System.GetDefaultBroadPhaseLayerFilter(DynamicLayer),
        m_Impl->System.GetDefaultLayerFilter(DynamicLayer), {}, {}, m_Impl->TempAllocator);
    m_Impl->PlayerConfig = settings;
    m_Impl->Player = std::move(player);
}

std::optional<PlayerState> PhysicsWorld::GetPlayerState() const
{
    if (!m_Impl->Player)
        return std::nullopt;
    const auto& character = *m_Impl->Player;
    const auto feet = character.GetPosition();
    return PlayerState{glm::vec3(feet.GetX(), feet.GetY(), feet.GetZ()),
        character.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround,
        m_Impl->PlayerLandingImpactSpeed};
}

std::optional<PlayerLandingPrediction> PhysicsWorld::PredictPlayerLanding(float lookAheadSeconds) const
{
    const auto* player = m_Impl->Player.get();
    if (!player || !std::isfinite(lookAheadSeconds) || lookAheadSeconds <= 0.0F ||
        player->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround)
        return std::nullopt;

    const float verticalSpeed = player->GetLinearVelocity().GetY();
    if (verticalSpeed >= -0.08F) return std::nullopt;
    const auto& system = m_Impl->System;
    const auto gravity = system.GetGravity();
    const auto velocity = m_Impl->PlayerHorizontalVelocity + JPH::Vec3(0, verticalSpeed, 0);
    const auto origin = player->GetCenterOfMassTransform();
    const auto broadPhaseFilter = system.GetDefaultBroadPhaseLayerFilter(DynamicLayer);
    const auto objectFilter = system.GetDefaultLayerFilter(DynamicLayer);
    JPH::ShapeCastSettings settings;
    settings.mUseShrunkenShapeAndConvexRadius = true;
    settings.mActiveEdgeMode = JPH::EActiveEdgeMode::CollideOnlyWithActive;

    // 将短抛物线按时间切成三段，每段扫掠同一个胶囊，包含实际水平运动。
    constexpr int segments = 3;
    const float segmentTime = lookAheadSeconds / segments;
    auto previous = JPH::Vec3::sZero();
    for (int segment = 0; segment < segments; ++segment)
    {
        const float t = (segment + 1) * segmentTime;
        const auto next = velocity * t + gravity * (0.5F * t * t);
        const auto displacement = next - previous;
        const auto start = origin.PostTranslated(previous);
        const auto baseOffset = start.GetTranslation();
        LandingCastCollector collector(*player, baseOffset, displacement);
        const JPH::RShapeCast cast(player->GetShape(), JPH::Vec3::sReplicate(1.0F), start, displacement);
        system.GetNarrowPhaseQuery().CastShape(cast, settings, baseOffset, collector, broadPhaseFilter, objectFilter);
        if (collector.Fraction)
        {
            const float seconds = (segment + *collector.Fraction) * segmentTime;
            return PlayerLandingPrediction{seconds, -verticalSpeed - gravity.GetY() * seconds};
        }
        previous = next;
    }
    return std::nullopt;
}

void PhysicsWorld::Step(float fixedSeconds, const PlayerInput& input)
{
    if (m_Impl->Player)
    {
        auto& character = *m_Impl->Player;
        const auto& config = m_Impl->PlayerConfig;
        auto& system = m_Impl->System;
        const auto gravity = system.GetGravity();

        glm::vec3 wishDirection(input.MoveDirection.x, 0.0F, input.MoveDirection.z);
        if (!IsFinite(wishDirection))
            wishDirection = glm::vec3(0.0F);
        const float wishLengthSquared = glm::dot(wishDirection, wishDirection);
        if (wishLengthSquared > 1.0F)
            wishDirection /= std::sqrt(wishLengthSquared);

        character.UpdateGroundVelocity();
        const float verticalSpeed = character.GetLinearVelocity().GetY();
        const auto groundVelocity = character.GetGroundVelocity();
        const bool wasSupported = character.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
        const bool grounded = wasSupported &&
            verticalSpeed <= groundVelocity.GetY() + 0.1F;
        const bool jumping = grounded && input.JumpPressed;
        auto velocity = grounded ? groundVelocity : JPH::Vec3(0.0F, verticalSpeed, 0.0F);
        if (jumping)
            velocity += JPH::Vec3(0.0F, config.JumpSpeed, 0.0F);
        const float moveSpeed = input.RunHeld ? config.RunSpeed : config.WalkSpeed;
        velocity += JPH::Vec3(wishDirection.x, 0.0F, wishDirection.z) * moveSpeed;
        // CharacterVirtual 由调用方积分重力，传给 ExtendedUpdate 的重力负责对支撑刚体施力。
        velocity += gravity * fixedSeconds;
        character.SetLinearVelocity(velocity);

        JPH::CharacterVirtual::ExtendedUpdateSettings update;
        update.mStickToFloorStepDown = JPH::Vec3(0.0F, -config.FloorSnap, 0.0F);
        update.mWalkStairsStepUp = JPH::Vec3(0.0F, config.StepHeight, 0.0F);
        const auto previousPosition = character.GetPosition();
        character.ExtendedUpdate(fixedSeconds, gravity, update,
            system.GetDefaultBroadPhaseLayerFilter(DynamicLayer),
            system.GetDefaultLayerFilter(DynamicLayer), {}, {}, m_Impl->TempAllocator);

        // 上升途中被天花板阻挡时，用实际位移限制下一步速度，避免继续顶住上方。
        const JPH::Vec3 delta(character.GetPosition() - previousPosition);
        const float rise = delta.GetY();
        m_Impl->PlayerHorizontalVelocity = JPH::Vec3(delta.GetX(), 0, delta.GetZ()) / fixedSeconds;
        const bool hasLanded = !wasSupported &&
            character.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
        // 使用碰撞前速度，并扣除支撑物的竖直速度。
        m_Impl->PlayerLandingImpactSpeed = hasLanded
            ? std::max(0.0F, character.GetGroundVelocity().GetY() - velocity.GetY()) : 0.0F;
        if ((!grounded || jumping) && velocity.GetY() > 0.0F && rise + 0.002F < velocity.GetY() * fixedSeconds)
        {
            const auto nextVelocity = character.GetLinearVelocity();
            character.SetLinearVelocity(JPH::Vec3(nextVelocity.GetX(),
                std::max(0.0F, rise / fixedSeconds), nextVelocity.GetZ()));
        }
    }

    // 角色接触时施加的冲量随这个固定步进入刚体求解。
    const auto error = m_Impl->System.Update(
        fixedSeconds, 1, &m_Impl->TempAllocator, &m_Impl->Jobs);
    if (error != JPH::EPhysicsUpdateError::None)
        throw std::runtime_error("Jolt physics step exceeded collision capacity");
}

void PhysicsWorld::SyncTransforms(Scene& scene) const
{
    const auto& bodies = m_Impl->System.GetBodyInterface();
    for (const auto& binding : m_Impl->Bindings)
    {
        if (!binding.Dynamic)
            continue;

        auto* transform = scene.FindTransform(binding.Entity);
        if (!transform)
            continue;

        JPH::RVec3 position;
        JPH::Quat orientation;
        bodies.GetPositionAndRotation(binding.Body, position, orientation);
        const glm::quat rotation(
            orientation.GetW(), orientation.GetX(), orientation.GetY(), orientation.GetZ());
        const glm::vec3 center(position.GetX(), position.GetY(), position.GetZ());
        transform->Position = center - rotation * binding.LocalOffset;

        // Transform::Matrix 按 Z、Y、X 组装旋转，按相同顺序还原欧拉角。
        glm::vec3 angles;
        glm::extractEulerAngleZYX(glm::mat4_cast(rotation), angles.z, angles.y, angles.x);
        transform->RotationDegrees = glm::degrees(angles);
    }
}

} // namespace MyEngine
