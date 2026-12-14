// 文件职责：声明拥有 Layer 所有权的栈容器，并区分普通 Layer 与优先接收事件的 Overlay。
// 提供挂载、统一卸载及正向和反向遍历接口，支持更新顺序与事件传播顺序。

#pragma once

#include <MyEngine/Core/Layer.h>

#include <cstddef>
#include <memory>
#include <vector>

namespace MyEngine {

class LayerStack
{
public:
    // vector 持有每个 Layer 的唯一所有者；清空容器即自动销毁 Layer。
    using Container = std::vector<std::unique_ptr<Layer>>;
    using Iterator = Container::iterator;
    using ReverseIterator = Container::reverse_iterator;

    LayerStack() = default;
    ~LayerStack();

    LayerStack(const LayerStack&) = delete;
    LayerStack& operator=(const LayerStack&) = delete;

    // 普通 Layer 放在 Overlay 前，Overlay 位于栈顶并优先接收事件。
    // 返回的 Layer& 不延长对象寿命；Clear 后不能再使用。
    Layer& PushLayer(std::unique_ptr<Layer> layer);
    Layer& PushOverlay(std::unique_ptr<Layer> overlay);
    // 先反向 OnDetach，再释放 unique_ptr 所拥有的对象。
    void Clear();

    [[nodiscard]] std::size_t Size() const { return m_Layers.size(); }
    [[nodiscard]] Layer& At(std::size_t index) { return *m_Layers.at(index); }

    // 正向迭代用于更新，反向迭代用于事件传播；遍历期间不要增删 Layer。
    Iterator begin() { return m_Layers.begin(); }
    Iterator end() { return m_Layers.end(); }
    ReverseIterator rbegin() { return m_Layers.rbegin(); }
    ReverseIterator rend() { return m_Layers.rend(); }

private:
    Container m_Layers;
    // 指向普通 Layer 区与 Overlay 区的分界位置。
    std::size_t m_LayerInsertIndex = 0;
};

} // namespace MyEngine
