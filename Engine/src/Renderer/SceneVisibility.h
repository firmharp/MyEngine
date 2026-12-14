// 文件职责：按相机或灯光视锥查询绘制项，缓存并更新世界空间 BVH。
#pragma once

#include <MyEngine/Renderer/RenderSnapshot.h>

#include <span>

namespace MyEngine {
    class SceneVisibility final
    {
    public:
        // 返回本次是否全量重建。索引始终指向当前快照中的绘制项。
        bool Prepare(std::span<const RenderItem> items);
        void Query(std::span<const RenderItem> items, VisibilityMode mode, const glm::mat4& clipFromWorld,
            std::vector<std::size_t>& output, std::size_t& boxTests) const;

    private:
        struct Node
        {
            ModelBounds Bounds;
            std::size_t First, End, Parent;
            std::size_t Left = 0, Right = 0;
        };
        std::size_t Build(std::size_t first, std::size_t end, std::size_t parent);
        void Refit(std::size_t nodeIndex);

        std::vector<ModelBounds> m_Boxes;
        std::vector<std::size_t> m_Indices;
        std::vector<std::size_t> m_Leaves;
        std::vector<std::size_t> m_Changed;
        std::vector<Node> m_Nodes;
    };
}
