// 文件职责：验证事件类型分发、Layer 生命周期与事件传播等核心逻辑。
// 同时覆盖场景数据校验、序列化兼容、原生脚本和运行时物理等无需场景 GPU 渲染的行为。

#include <MyEngine/Core/Events/ApplicationEvent.h>
#include <MyEngine/Core/LayerStack.h>
#include <MyEngine/Core/Events/KeyEvent.h>
#include <MyEngine/Core/Events/MouseEvent.h>
#include <MyEngine/Scene/SceneSerializer.h>
#include <MyEngine/Scene/NativeScript.h>
#include <MyEngine/Scene/SceneRuntime.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// 将生命周期记录到外部容器，观察 LayerStack 的挂载与卸载顺序。
class RecordingLayer final : public MyEngine::Layer
{
public:
    RecordingLayer(std::string name, std::vector<std::string>& calls)
        : Layer(std::move(name)), m_Calls(calls)
    {
    }

    void OnAttach() override { m_Calls.push_back("attach:" + Name()); }
    void OnDetach() override { m_Calls.push_back("detach:" + Name()); }

private:
    std::vector<std::string>& m_Calls;
};

// 验证类型匹配、事件数据、消费标志和类别。
void TestEventDispatch()
{
    MyEngine::WindowResizeEvent event(1920, 1080);
    MyEngine::EventDispatcher dispatcher(event);

    bool called = false;
    const bool matched = dispatcher.Dispatch<MyEngine::WindowResizeEvent>(
        [&called](MyEngine::WindowResizeEvent& resizeEvent) {
            called = true;
            assert(resizeEvent.Width() == 1920);
            assert(resizeEvent.Height() == 1080);
            return true;
        });

    assert(matched);
    assert(called);
    assert(event.Handled);
    assert(event.IsInCategory(MyEngine::EventCategoryApplication));
}

void TestLayerOrderingAndLifetime()
{
    // calls 先构造后销毁，保证 Layer::OnDetach 使用的借用引用仍有效。
    std::vector<std::string> calls;
    {
        // 离开内部作用域时 stack 自动销毁，其 unique_ptr 自动释放 Layer。
        MyEngine::LayerStack stack;
        stack.PushLayer(std::make_unique<RecordingLayer>("world", calls));
        stack.PushOverlay(std::make_unique<RecordingLayer>("debug", calls));

        assert(stack.Size() == 2);
        assert(stack.At(0).Name() == "world");
        assert(stack.At(1).Name() == "debug");
        assert((calls == std::vector<std::string>{"attach:world", "attach:debug"}));
    }

    assert((calls == std::vector<std::string>{
        "attach:world", "attach:debug", "detach:debug", "detach:world"}));
}

// 验证错误类型不触发 handler，以及后续观察者不能撤销 Handled。
void TestInputDispatch()
{
    MyEngine::KeyPressedEvent key(MyEngine::Key::Escape, true, 1, 2);
    assert(key.Key() == MyEngine::Key::Escape && key.IsRepeat());
    assert(key.Scancode() == 1 && key.Modifiers() == 2);
    assert(key.IsInCategory(MyEngine::EventCategoryInput));
    assert(key.IsInCategory(MyEngine::EventCategoryKeyboard));
    bool wrongHandlerCalled = false;
    MyEngine::EventDispatcher dispatcher(key);
    const bool matched = dispatcher.Dispatch<MyEngine::MouseMovedEvent>([&](auto&) {
        wrongHandlerCalled = true;
        return true;
    });
    assert(!matched && !wrongHandlerCalled && !key.Handled);
    key.Handled = true;
    dispatcher.Dispatch<MyEngine::KeyPressedEvent>([](auto&) { return false; });
    assert(key.Handled); // 后续返回 false 的观察者不能清除已消费状态。
    MyEngine::MouseScrolledEvent scroll(1.5, -2.0);
    assert(scroll.XOffset() == 1.5 && scroll.YOffset() == -2.0);
    assert(scroll.IsInCategory(MyEngine::EventCategoryMouse));
    MyEngine::KeyTypedEvent text(0x4E2D);
    assert(text.Codepoint() == 0x4E2D);
}

void TestSceneFile()
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::current_path() /
        ("MyEngine-scene-test-" + std::to_string(stamp) + ".scene");
    const struct SceneFileCleanup
    {
        const std::filesystem::path& Path;
        ~SceneFileCleanup()
        {
            std::error_code error;
            std::filesystem::remove(Path, error);
        }
    } cleanup{path};

    MyEngine::Scene scene;
    MyEngine::TransformComponent transform;
    transform.Position = {0.123456789F, -2.0F, 3.0F};
    transform.RotationDegrees = {10.0F, 20.0F, 30.0F};
    transform.Scale = {0.65F, 2.0F, 1.0F};
    const auto id = scene.CreateEntity("Test \"entity\" with spaces", transform);
    const bool scriptAssigned = scene.SetNativeScript(id,
        MyEngine::NativeScriptComponent{MyEngine::NativeScriptType::Rotate, -90.0F});
    assert(scriptAssigned);
    MyEngine::BoxPhysicsComponent physics;
    physics.Body = {MyEngine::RigidBodyType::Dynamic, 0.75F, 0.25F, 24.0F};
    physics.Collider = {{0.5F, 1.0F, 1.5F}, {0.0F, 0.25F, 0.0F}};
    const bool physicsAssigned = scene.SetBoxPhysics(id, physics);
    assert(physicsAssigned);
    MyEngine::SceneSerializer::Save(scene, path);
    const auto loaded = MyEngine::SceneSerializer::Load(path);
    assert(loaded.Entities().size() == 1);
    const auto& entity = loaded.Entities().front();
    assert(entity.Name == scene.Entities().front().Name);
    assert(entity.Transform.Position == transform.Position);
    assert(entity.Transform.RotationDegrees == transform.RotationDegrees);
    assert(entity.Transform.Scale == transform.Scale);
    assert(!entity.RenderModel.Asset);
    assert(entity.NativeScript &&
        entity.NativeScript->Type == MyEngine::NativeScriptType::Rotate &&
        entity.NativeScript->DegreesPerSecond == -90.0F);
    assert(entity.BoxPhysics &&
        entity.BoxPhysics->Body.Type == MyEngine::RigidBodyType::Dynamic &&
        entity.BoxPhysics->Body.Friction == physics.Body.Friction &&
        entity.BoxPhysics->Body.Restitution == physics.Body.Restitution &&
        entity.BoxPhysics->Body.MassKg == physics.Body.MassKg &&
        entity.BoxPhysics->Collider.HalfExtents == physics.Collider.HalfExtents &&
        entity.BoxPhysics->Collider.Offset == physics.Collider.Offset);

    scene.FindTransform(id)->Scale.x = 0.0F;
    bool invalidSaveRejected = false;
    try { MyEngine::SceneSerializer::Save(scene, path); }
    catch (const std::runtime_error&) { invalidSaveRejected = true; }
    assert(invalidSaveRejected);
    const auto previousSave = MyEngine::SceneSerializer::Load(path);
    assert(previousSave.Entities().front().Transform.Scale == transform.Scale);

    scene.Clear();
    MyEngine::SceneSerializer::Save(scene, path);
    const auto empty = MyEngine::SceneSerializer::Load(path);
    assert(empty.Entities().empty());

    const auto firstCamera = scene.CreateEntity(
        "Camera A", {}, nullptr, MyEngine::CameraComponent{});
    const auto secondCamera = scene.CreateEntity(
        "Camera B", transform, nullptr, MyEngine::CameraComponent{60.0F, 0.2F, 250.0F});
    const bool firstAssigned = scene.SetPrimaryCamera(firstCamera);
    const bool secondAssigned = scene.SetPrimaryCamera(secondCamera);
    assert(firstAssigned && secondAssigned);
    MyEngine::SceneSerializer::Save(scene, path);
    auto cameras = MyEngine::SceneSerializer::Load(path);
    assert(cameras.Entities().size() == 2 && cameras.Entities().front().Camera);
    const auto* primary = cameras.PrimaryCamera();
    assert(primary && primary->Name == "Camera B" && primary->ID != secondCamera);
    assert(primary->Transform.Position == transform.Position);
    assert(primary->Camera->FovDegrees == 60.0F);
    assert(primary->Camera->NearClip == 0.2F && primary->Camera->FarClip == 250.0F);
    const bool removed = cameras.DestroyEntity(primary->ID);
    assert(removed && !cameras.PrimaryCamera());

    std::ofstream(path) << "MYENGINE_SCENE 1\n1\n"
                        << "entity \"Legacy\" 0 0 0 0 0 0 1 1 1 \"\"\n";
    const auto legacy = MyEngine::SceneSerializer::Load(path);
    assert(legacy.Entities().size() == 1 && legacy.Entities().front().Name == "Legacy");
    assert(!legacy.Entities().front().Camera && !legacy.PrimaryCamera());
    assert(!legacy.Entities().front().NativeScript);

    std::ofstream(path) << "MYENGINE_SCENE 2\n1\n"
                        << "entity \"Camera\" 0 0 0 0 0 0 1 1 1 \"\" 1 1 45 0.1 100\n";
    const auto cameraOnly = MyEngine::SceneSerializer::Load(path);
    assert(cameraOnly.PrimaryCamera() && !cameraOnly.PrimaryCamera()->NativeScript);

    std::ofstream(path) << "MYENGINE_SCENE 3\n1\n"
                        << "entity \"Unknown\" 0 0 0 0 0 0 1 1 1 \"\" 0 1 Unknown 45\n";
    bool unknownScriptRejected = false;
    try { static_cast<void>(MyEngine::SceneSerializer::Load(path)); }
    catch (const std::runtime_error&) { unknownScriptRejected = true; }
    assert(unknownScriptRejected);

    std::ofstream(path) << "MYENGINE_SCENE 2\n2\n"
                        << "entity \"Camera A\" 0 0 0 0 0 0 1 1 1 \"\" 1 1 45 0.1 100\n"
                        << "entity \"Camera B\" 0 0 0 0 0 0 1 1 1 \"\" 1 1 45 0.1 100\n";
    bool duplicatePrimaryRejected = false;
    try { static_cast<void>(MyEngine::SceneSerializer::Load(path)); }
    catch (const std::runtime_error&) { duplicatePrimaryRejected = true; }
    assert(duplicatePrimaryRejected);

    std::ofstream(path) << "MYENGINE_SCENE 1\n1\nentity \"Incomplete\"\n";
    bool invalidLoadRejected = false;
    try { static_cast<void>(MyEngine::SceneSerializer::Load(path)); }
    catch (const std::runtime_error&) { invalidLoadRejected = true; }
    assert(invalidLoadRejected);
}

void TestRuntimeSceneCopy()
{
    MyEngine::Scene editor;
    MyEngine::TransformComponent transform;
    transform.RotationDegrees.y = 30.0F;
    const auto entity = editor.CreateEntity("Runtime target", transform);
    const bool scriptAssigned = editor.SetNativeScript(entity, MyEngine::NativeScriptComponent{});
    assert(scriptAssigned);
    const auto camera = editor.CreateEntity(
        "Camera", {}, nullptr, MyEngine::CameraComponent{});
    const bool primaryAssigned = editor.SetPrimaryCamera(camera);
    assert(primaryAssigned);

    auto runtime = editor;
    assert(runtime.PrimaryCamera() && runtime.PrimaryCamera()->ID == camera);
    runtime.FindTransform(entity)->RotationDegrees.y = 75.0F;
    const bool scriptRemoved = runtime.SetNativeScript(entity, std::nullopt);
    assert(scriptRemoved && !runtime.FindNativeScript(entity) && editor.FindNativeScript(entity));
    runtime.FindCamera(camera)->FovDegrees = 60.0F;
    assert(editor.FindTransform(entity)->RotationDegrees.y == 30.0F);
    assert(editor.PrimaryCamera()->Camera->FovDegrees == 45.0F);

    const bool cameraRemoved = runtime.DestroyEntity(camera);
    assert(cameraRemoved && !runtime.PrimaryCamera());
    assert(editor.PrimaryCamera()->ID == camera);
    runtime = editor;
    assert(runtime.FindTransform(entity)->RotationDegrees.y == 30.0F);
}

struct RuntimeScriptCalls
{
    int Created = 0;
    int Updated = 0;
    int Destroyed = 0;
};

class RuntimeProbeScript final : public MyEngine::NativeScript
{
public:
    RuntimeProbeScript(MyEngine::Scene& scene, MyEngine::EntityID entity, RuntimeScriptCalls& calls)
        : NativeScript(scene, entity), m_Calls(calls)
    {
    }

    void OnCreate() noexcept override { ++m_Calls.Created; }

    void OnUpdate(MyEngine::Timestep timestep) override
    {
        ++m_Calls.Updated;
        FindTransform()->Position.z += timestep.Seconds();
    }

    void OnDestroy() noexcept override
    {
        assert(FindTransform() != nullptr);
        ++m_Calls.Destroyed;
    }

private:
    RuntimeScriptCalls& m_Calls;
};

void TestPhysicsRuntime()
{
    MyEngine::Scene editor;
    MyEngine::TransformComponent floor;
    floor.Position.y = -0.1F;
    floor.Scale = {10.0F, 0.2F, 10.0F};
    const auto floorID = editor.CreateEntity("Floor", floor);
    const bool floorAssigned = editor.SetBoxPhysics(floorID, MyEngine::BoxPhysicsComponent{});
    assert(floorAssigned);

    MyEngine::TransformComponent cube;
    cube.Position.y = 3.0F;
    const auto cubeID = editor.CreateEntity("Cube", cube);
    MyEngine::BoxPhysicsComponent dynamic;
    dynamic.Body.Type = MyEngine::RigidBodyType::Dynamic;
    dynamic.Collider.Offset.y = 0.25F;
    const bool cubeAssigned = editor.SetBoxPhysics(cubeID, dynamic);
    assert(cubeAssigned);

    const auto camera = editor.CreateEntity("Camera", {}, nullptr, MyEngine::CameraComponent{});
    const bool cameraAssigned = editor.SetPrimaryCamera(camera);
    assert(cameraAssigned);
    const auto scripted = editor.CreateEntity("Scripted entity", {});
    const bool scriptAssigned = editor.SetNativeScript(scripted, MyEngine::NativeScriptComponent{});
    const bool physicsScriptAssigned = editor.SetNativeScript(cubeID, MyEngine::NativeScriptComponent{});
    assert(scriptAssigned && physicsScriptAssigned);

    RuntimeScriptCalls calls;
    MyEngine::SceneRuntime runtime;
    bool rejected = false;
    try
    {
        runtime.Start(editor, [](auto&, auto, const auto&) -> std::unique_ptr<MyEngine::NativeScript> {
            return nullptr;
        });
    }
    catch (const std::runtime_error&)
    {
        rejected = true;
    }
    assert(rejected && runtime.ActiveScene() == nullptr);

    const auto createScript = [&](MyEngine::Scene& scene, MyEngine::EntityID id, const auto&) {
        assert(id == scripted);
        return std::make_unique<RuntimeProbeScript>(scene, id, calls);
    };
    for (int run = 0; run < 2; ++run)
    {
        runtime.Start(editor, createScript);
        assert(runtime.ActiveScene() != &editor && calls.Created == run + 1);
        for (int frame = 0; frame < 360; ++frame)
            runtime.Update(MyEngine::Timestep(1.0F / 120.0F));

        // 地板顶面在 0，盒中心落在 0.5，实体原点还要减去 0.25 的偏移。
        const auto& entities = runtime.ActiveScene()->Entities();
        assert(entities[0].ID == floorID && entities[0].Transform.Position == floor.Position);
        assert(entities[1].ID == cubeID && std::abs(entities[1].Transform.Position.y - 0.25F) < 0.05F);
        assert(entities[3].ID == scripted && std::abs(entities[3].Transform.Position.z - 3.0F) < 0.01F);
        assert(editor.FindTransform(cubeID)->Position == cube.Position);
        assert(editor.FindTransform(scripted)->Position.z == 0.0F);
        assert(calls.Updated == (run + 1) * 360);

        runtime.Stop();
        runtime.Stop();
        assert(runtime.ActiveScene() == nullptr && calls.Destroyed == run + 1);
    }
}

void TestPlayerRuntime()
{
    MyEngine::Scene editor;
    const auto camera = editor.CreateEntity("Camera", {}, nullptr, MyEngine::CameraComponent{});
    const bool cameraAssigned = editor.SetPrimaryCamera(camera);
    assert(cameraAssigned);

    MyEngine::SceneRuntime runtime;
    MyEngine::PlayerSettings player{.SpawnFeet = {0.0F, 1.0F, 0.0F}};
    const MyEngine::Timestep tick(1.0F / 60.0F);
    runtime.Start(editor, {}, player);
    for (int i = 0; i < 15; ++i) runtime.Update(tick);
    const auto falling = runtime.GetPlayerState();
    assert(falling && !falling->Grounded && falling->Feet.y < 0.8F);
    runtime.Stop();

    MyEngine::TransformComponent floor;
    floor.Position.y = -0.1F;
    floor.Scale = {20.0F, 0.2F, 20.0F};
    const auto floorID = editor.CreateEntity("Floor", floor);
    const bool floorAssigned = editor.SetBoxPhysics(floorID, MyEngine::BoxPhysicsComponent{});
    assert(floorAssigned);

    MyEngine::TransformComponent wall;
    wall.Position = {2.0F, 1.5F, -1.5F};
    wall.Scale = {0.2F, 3.0F, 12.0F};
    const auto wallID = editor.CreateEntity("Wall", wall);
    const bool wallAssigned = editor.SetBoxPhysics(wallID, MyEngine::BoxPhysicsComponent{});
    assert(wallAssigned);

    MyEngine::TransformComponent crate;
    crate.Position = {-2.0F, 0.2F, 0.0F};
    crate.Scale = glm::vec3(0.4F);
    const auto crateID = editor.CreateEntity("Pushable box", crate);
    MyEngine::BoxPhysicsComponent dynamic;
    dynamic.Body.Type = MyEngine::RigidBodyType::Dynamic;
    dynamic.Body.Friction = 0.3F;
    const bool crateAssigned = editor.SetBoxPhysics(crateID, dynamic);
    assert(crateAssigned);

    runtime.Start(editor, {}, player);
    for (int i = 0; i < 90; ++i) runtime.Update(tick);
    const auto grounded = runtime.GetPlayerState();
    assert(grounded && grounded->Grounded && std::abs(grounded->Feet.y) < 0.03F);

    // 短帧内的按下事件必须等到下个固定步，不得因为这一帧没步进而丢失。
    runtime.Update(MyEngine::Timestep(1.0F / 240.0F), {.JumpPressed = true});
    assert(runtime.GetPlayerState()->Feet == grounded->Feet);
    runtime.Update(tick);
    assert(runtime.GetPlayerState()->Feet.y > grounded->Feet.y + 0.05F);
    float peak = grounded->Feet.y;
    for (int i = 0; i < 100; ++i)
    {
        runtime.Update(tick);
        peak = std::max(peak, runtime.GetPlayerState()->Feet.y);
    }
    assert(peak > 1.0F && runtime.GetPlayerState()->Grounded && std::abs(runtime.GetPlayerState()->Feet.y) < 0.03F);

    for (int i = 0; i < 110; ++i)
        runtime.Update(tick, {.MoveDirection = {1.0F, 0.0F, -1.0F}});
    const auto slide = runtime.GetPlayerState()->Feet;
    assert(slide.x > 1.4F && slide.x < 1.66F && slide.z < -4.5F);
    runtime.Stop();
    assert(!runtime.GetPlayerState());

    runtime.Start(editor, {}, player);
    assert(runtime.GetPlayerState()->Feet == player.SpawnFeet);
    for (int i = 0; i < 90; ++i) runtime.Update(tick);
    for (int i = 0; i < 90; ++i) runtime.Update(tick, {.MoveDirection = {-1.0F, 0.0F, 0.0F}});
    const auto& runtimeCrate = runtime.ActiveScene()->Entities().back().Transform;
    assert(runtimeCrate.Position.x < crate.Position.x - 0.25F);
    assert(editor.FindTransform(crateID)->Position == crate.Position);
    runtime.Stop();

    MyEngine::TransformComponent step;
    step.Position = {0.0F, 0.10F, -1.70F};
    step.Scale = {1.5F, 0.20F, 1.5F};
    const auto stepID = editor.CreateEntity("Low step", step);
    const bool stepAssigned = editor.SetBoxPhysics(stepID, MyEngine::BoxPhysicsComponent{});
    assert(stepAssigned);
    runtime.Start(editor, {}, player);
    for (int i = 0; i < 90; ++i) runtime.Update(tick);
    float highestStep = 0.0F;
    for (int i = 0; i < 35; ++i)
    {
        runtime.Update(tick, {.MoveDirection = {0.0F, 0.0F, -1.0F}});
        highestStep = std::max(highestStep, runtime.GetPlayerState()->Feet.y);
    }
    assert(highestStep > 0.16F && runtime.GetPlayerState()->Feet.z < -1.5F);
    runtime.Stop();

    runtime.Start(editor, {});
    assert(!runtime.GetPlayerState());
    runtime.Stop();
}

} // namespace

// assert 在定义 NDEBUG 的配置中会禁用，当前测试应使用 Debug 运行。
int main()
{
    TestEventDispatch();
    TestLayerOrderingAndLifetime();
    TestInputDispatch();
    TestSceneFile();
    TestRuntimeSceneCopy();
    TestPhysicsRuntime();
    TestPlayerRuntime();
    return 0;
}
