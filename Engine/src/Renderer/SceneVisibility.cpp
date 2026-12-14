// 文件职责：实现 OpenGL 视锥的 AABB 测试、线性筛选和 BVH 的建树、更新与查询。
#include "SceneVisibility.h"

#include <algorithm>
#include <numeric>

namespace MyEngine {
    namespace {
        enum class FrustumRelation { Outside, Intersecting, Inside };

        class Frustum final
        {
        public:
            explicit Frustum(const glm::mat4& clipFromWorld)
            {
                // GLM 按列索引，转置后取得行。OpenGL 的裁剪区间为 [-w,+w]。
                const auto rows = glm::transpose(clipFromWorld);
                m_Planes = {rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1],
                    rows[3] - rows[1], rows[3] + rows[2], rows[3] - rows[2]};
                for (std::size_t i = 0; i < m_Planes.size(); ++i)
                    m_Tolerances[i] = 0.0001F * glm::length(glm::vec3(m_Planes[i]));
            }

            FrustumRelation Classify(const ModelBounds& bounds) const
            {
                const auto center = (bounds.Min + bounds.Max) * 0.5F;
                const auto half = (bounds.Max - bounds.Min) * 0.5F;
                bool inside = true;
                for (std::size_t i = 0; i < m_Planes.size(); ++i)
                {
                    const auto& plane = m_Planes[i];
                    const auto normal = glm::vec3(plane);
                    const float distance = glm::dot(normal, center) + plane.w;
                    const float radius = glm::dot(glm::abs(normal), half);
                    const float tolerance = m_Tolerances[i];
                    if (distance + radius < -tolerance) return FrustumRelation::Outside;
                    inside &= distance - radius >= tolerance;
                }
                return inside ? FrustumRelation::Inside : FrustumRelation::Intersecting;
            }

        private:
            std::array<glm::vec4, 6> m_Planes;
            std::array<float, 6> m_Tolerances;
        };

        void Include(ModelBounds& bounds, const ModelBounds& other)
        {
            bounds.Min = glm::min(bounds.Min, other.Min);
            bounds.Max = glm::max(bounds.Max, other.Max);
        }
    }

    // 为 m_Indices 的非空区间 [first, end) 建子树，接收父节点下标，返回子树根节点下标。
    std::size_t SceneVisibility::Build(std::size_t first, std::size_t end, std::size_t parent)
    { // 每次递归调用只处理传入的这一组绘制项。
        const auto index = m_Nodes.size(); // 下一个追加到 m_Nodes 的节点会占用这个下标。
        auto bounds = m_Boxes[m_Indices[first]]; // 先用本组第一个物体的世界 AABB 初始化节点包围盒。
        const auto firstCenter = (bounds.Min + bounds.Max) * 0.5F; // AABB 两个对角点的中点就是盒子中心。
        ModelBounds centers{firstCenter, firstCenter}; // 另建一个盒子，只记录各物体中心点的分布范围。
        for (auto i = first + 1; i < end; ++i) // 第一个物体已用来初始化，从第二个物体开始合并。
        { // 对每个物体分别更新节点包围盒和中心点范围。
            const auto& box = m_Boxes[m_Indices[i]]; // i 是排列后的槽位，m_Indices[i] 才是原始绘制项下标。
            Include(bounds, box); // 逐轴取更小的 Min 和更大的 Max，让节点盒子包住这个物体。
            const auto center = (box.Min + box.Max) * 0.5F; // 计算当前物体的世界 AABB 中心。
            Include(centers, {center, center}); // 把中心视为零大小的盒子，合并到中心点范围。
        } // bounds 已覆盖整组物体，centers 已覆盖整组中心点。
        m_Nodes.push_back({bounds, first, end, parent}); // 先保存节点及其范围，左右子节点下标初始为 0。
        constexpr std::size_t leafSize = 6; // 每个叶节点最多容纳 6 个绘制项。
        if (end - first <= leafSize) // 半开区间的长度就是这一组包含的物体数。
        { // 物体数达到停止条件，当前节点直接成为叶节点。
            for (auto i = first; i < end; ++i) // 遍历落在这个叶节点内的全部绘制项。
                m_Leaves[m_Indices[i]] = index; // 记录物体到叶节点的映射，包围盒变化时可直接找到叶节点。
            return index; // 叶节点已经建好，把它的下标交给调用者。
        } // 更大的分组继续拆成左右两组。

        const auto span = centers.Max - centers.Min; // 计算中心点在 X、Y、Z 三个轴上的跨度。
        int axis = span.y > span.x ? 1 : 0; // 先从 X 和 Y 中选跨度较大的轴，下标 0 和 1 分别对应 X 和 Y。
        if (span.z > span[axis]) axis = 2; // 如果 Z 更宽，就沿 Z 划分，下标 2 对应 Z。
        const auto middle = first + (end - first) / 2; // 按数量均分，middle 是右组的第一个槽位。
        // 按选定轴的中心坐标，以 middle 为界重排索引，只需划分两组。
        std::nth_element(m_Indices.begin() + first, m_Indices.begin() + middle, m_Indices.begin() + end,
            [&](std::size_t a, std::size_t b) { // 比较器收到的是两个原始绘制项下标。
                const auto& left = m_Boxes[a]; // 按下标取得待比较的第一个物体的包围盒。
                const auto& right = m_Boxes[b]; // 按下标取得待比较的第二个物体的包围盒。
                // 比较同一轴上的 Min + Max，等价于比较中心坐标，省去两边相同的除以 2。
                return left.Min[axis] + left.Max[axis] < right.Min[axis] + right.Max[axis];
            }); // 划分完成，两组内部各自的顺序不影响建树。
        const auto left = Build(first, middle, index); // 为 [first, middle) 建左子树，父节点是当前节点。
        const auto right = Build(middle, end, index); // 为 [middle, end) 建右子树，父节点也是当前节点。
        m_Nodes[index].Left = left; // 从下标重新访问节点，递归追加节点时 vector 可能已扩容。
        m_Nodes[index].Right = right; // 写入右子树根节点下标，当前节点由此连接两棵子树。
        return index; // 返回当前子树的根节点下标，供上一层连接。
    } // 这一组的包围盒和树结构均已写入 m_Nodes。

    void SceneVisibility::Refit(std::size_t nodeIndex)
    {
        auto& leaf = m_Nodes[nodeIndex];
        leaf.Bounds = m_Boxes[m_Indices[leaf.First]];
        for (auto i = leaf.First + 1; i < leaf.End; ++i)
            Include(leaf.Bounds, m_Boxes[m_Indices[i]]);
        // 根节点父索引为自身。父盒总是重新由两个子盒合并，也能随移动收缩。
        while (nodeIndex != 0)
        {
            nodeIndex = m_Nodes[nodeIndex].Parent;
            auto& node = m_Nodes[nodeIndex];
            node.Bounds = m_Nodes[node.Left].Bounds;
            Include(node.Bounds, m_Nodes[node.Right].Bounds);
        }
    }

    bool SceneVisibility::Prepare(std::span<const RenderItem> items)
    {
        bool rebuild = items.size() != m_Boxes.size();
        m_Changed.clear();
        m_Boxes.resize(items.size());
        for (std::size_t i = 0; i < items.size(); ++i)
        {
            const auto& box = items[i].WorldBounds;
            if (!rebuild && (m_Boxes[i].Min != box.Min || m_Boxes[i].Max != box.Max))
                m_Changed.push_back(i);
            m_Boxes[i] = box;
        }
        rebuild |= m_Changed.size() > items.size() / 4;
        if (rebuild)
        {
            m_Nodes.clear();
            m_Indices.resize(items.size());
            m_Leaves.resize(items.size());
            std::iota(m_Indices.begin(), m_Indices.end(), std::size_t{0});
            if (!items.empty()) Build(0, items.size(), 0);
        }
        else
            for (auto index : m_Changed) Refit(m_Leaves[index]);
        return rebuild && !items.empty();
    }

    void SceneVisibility::Query(std::span<const RenderItem> items, VisibilityMode mode,
        const glm::mat4& clipFromWorld, std::vector<std::size_t>& output, std::size_t& boxTests) const
    {
        output.clear();
        if (mode == VisibilityMode::All)
        {
            output.resize(items.size());
            std::iota(output.begin(), output.end(), std::size_t{0});
            return;
        }
        const Frustum frustum(clipFromWorld);
        const auto testItem = [&](std::size_t index) {
            ++boxTests;
            if (frustum.Classify(items[index].WorldBounds) != FrustumRelation::Outside)
                output.push_back(index);
        };
        if (mode == VisibilityMode::Linear)
        {
            for (std::size_t i = 0; i < items.size(); ++i) testItem(i);
            return;
        }
        if (m_Nodes.empty()) return;

        const auto visit = [&](auto&& self, std::size_t index) -> void {
            const auto& node = m_Nodes[index];
            ++boxTests;
            const auto relation = frustum.Classify(node.Bounds);
            if (relation == FrustumRelation::Outside) return;
            if (relation == FrustumRelation::Inside)
                output.insert(output.end(), m_Indices.begin() + node.First, m_Indices.begin() + node.End);
            else if (node.Left == 0)
                for (auto i = node.First; i < node.End; ++i) testItem(m_Indices[i]);
            else
            {
                self(self, node.Left);
                self(self, node.Right);
            }
        };
        visit(visit, 0);
        // 保持原始绘制顺序和拾取编号，避免等深片元在两种筛选方式下改写顺序。
        std::sort(output.begin(), output.end());
    }
}
