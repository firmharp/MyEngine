// 文件职责：实现普通 Layer 与 Overlay 的有序插入、挂载和统一卸载。
// 由容器独占各层，清理时调用 OnDetach，并维护普通层与 Overlay 的分界位置。

#include <MyEngine/Core/LayerStack.h>

#include <stdexcept>

namespace MyEngine {

LayerStack::~LayerStack()
{
    Clear();
}

void LayerStack::Clear()
{
    // 先从顶层到底层执行卸载钩子；对象销毁交给下面的 unique_ptr 清理。
    for (auto iterator = m_Layers.rbegin(); iterator != m_Layers.rend(); ++iterator)
        (*iterator)->OnDetach();
    // clear 销毁所有 unique_ptr，每个指针自动销毁自己的派生 Layer。
    // OnDetach 的反向顺序有保证，不依赖 vector 的元素析构顺序。
    m_Layers.clear();
    m_LayerInsertIndex = 0;
}

Layer& LayerStack::PushLayer(std::unique_ptr<Layer> layer)
{
    if (!layer)
        throw std::invalid_argument("LayerStack cannot own a null layer");

    // 在 Overlay 之前插入普通层，move 将唯一所有权转入 vector 元素。
    auto iterator = m_Layers.emplace(m_Layers.begin() + m_LayerInsertIndex, std::move(layer));
    ++m_LayerInsertIndex;
    (*iterator)->OnAttach();
    // 第一次 * 得到 unique_ptr<Layer>，第二次 * 得到 Layer 对象的借用引用。
    return **iterator;
}

Layer& LayerStack::PushOverlay(std::unique_ptr<Layer> overlay)
{
    if (!overlay)
        throw std::invalid_argument("LayerStack cannot own a null overlay");

    // Overlay 放在容器末尾，事件反向遍历时优先收到事件。
    m_Layers.emplace_back(std::move(overlay));
    m_Layers.back()->OnAttach();
    return *m_Layers.back();
}

} // namespace MyEngine
