// 文件职责：定义原生 C++ 实体脚本基类及创建、更新、销毁钩子。
// 脚本保存场景引用和实体 ID，按需查询变换，避免长期持有可能因实体增删而失效的组件地址。

#pragma once

#include <MyEngine/Core/Timestep.h>
#include <MyEngine/Scene/Scene.h>

namespace MyEngine {

    class NativeScript
    {
    public:
        NativeScript(Scene& scene, EntityID entity)
            : m_Scene(scene), m_Entity(entity)
        {
        }

        virtual ~NativeScript() = default;
        virtual void OnCreate() noexcept {}
        virtual void OnUpdate(Timestep timestep) = 0;
        virtual void OnDestroy() noexcept {}

    protected:
        // 脚本借用运行时场景，按 ID 查询组件，避免长期保存可能失效的组件地址。
        [[nodiscard]] TransformComponent* FindTransform()
        {
            return m_Scene.FindTransform(m_Entity);
        }

    private:
        Scene& m_Scene;
        EntityID m_Entity;
    };

} // namespace MyEngine
