// 文件职责：对真实窗口执行快速集成验证，检查 OpenGL 上下文、尺寸回调、帧呈现和关闭流程。
// 同时检查相关帧缓冲行为以及窗口系统清理后再次初始化的可靠性。

#include <MyEngine/Core/Window.h>
#include <MyEngine/Core/Events/ApplicationEvent.h>
#include <MyEngine/Core/Log.h>
#include <MyEngine/Renderer/Framebuffer.h>
#include <chrono>
#include <stdexcept>
#include <exception>
#include <glad/gl.h>

// 桌面集成测试：需要显卡驱动，会短暂打开真实窗口后自动关闭。
int main()
{
    try
    {
        // 局部 unique_ptr 独占窗口；异常退出时也会自动销毁。
        auto window = MyEngine::Window::Create({"MyEngine Window Smoke Test", 640, 360, false});
        // 实际调用现代 OpenGL 函数，验证 GLAD 不仅编译成功，还正确加载了地址。
        if (!GLAD_GL_VERSION_3_3 || !glad_glGenVertexArrays)
            throw std::runtime_error("GLAD OpenGL 3.3 entry points are missing");
        GLuint vao = 0;
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        if (!glIsVertexArray(vao)) throw std::runtime_error("GLAD VAO validation failed");
        glBindVertexArray(0);
        glDeleteVertexArrays(1, &vao);
        // 验证整数拾取附件的背景值、像素方向和跨帧清除。
        {
            MyEngine::Framebuffer target(8, 8);
            window->BeginFrame();
            target.Begin({0.1F, 0.2F, 0.3F, 1.0F});
            if (target.ReadPickIndex(0, 0) != -1)
                throw std::runtime_error("Picking background must be empty");
            glEnable(GL_SCISSOR_TEST);
            glScissor(2, 5, 1, 1);
            const GLint pick[] = {7, 0, 0, 0};
            glClearBufferiv(GL_COLOR, 1, pick);
            glDisable(GL_SCISSOR_TEST);
            target.End();
            if (target.ReadPickIndex(2, 5) != 7 ||
                target.ReadPickIndex(2, 2) != -1 ||
                target.ReadPickIndex(8, 0) != -1)
                throw std::runtime_error("Picking pixel readback failed");
            target.Begin({0.0F, 0.0F, 0.0F, 1.0F});
            target.End();
            if (target.ReadPickIndex(2, 5) != -1 || glGetError() != GL_NO_ERROR)
                throw std::runtime_error("Picking attachment clear failed");
        }
        bool resized = false;
        int closeCount = 0;
        window->SetEventCallback([&](MyEngine::Event& event) {
            MyEngine::EventDispatcher dispatcher(event);
            dispatcher.Dispatch<MyEngine::WindowResizeEvent>([&](MyEngine::WindowResizeEvent& resize) {
                resized = resize.Width() == 800 && resize.Height() == 450;
                return false;
            });
            dispatcher.Dispatch<MyEngine::WindowCloseEvent>([&](MyEngine::WindowCloseEvent&) {
                ++closeCount;
                return true;
            });
        });
        // 验证 GLFW 的真实缩放回调，而不是人工构造一个 resize 事件。
        window->SetSize(800, 450);
        const auto start = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - start < std::chrono::seconds(2))
        {
            window->PollEvents();
            window->BeginFrame();
            window->Present();
        }
        if (!resized || window->Width() != 800 || window->Height() != 450)
            throw std::runtime_error("Real window resize callback failed");
        window->RequestClose();
        // 连续处理两次，确认关闭事件不会重复发出。
        window->PollEvents();
        window->PollEvents();
        if (closeCount != 1) throw std::runtime_error("Close must be emitted exactly once");

        // 验证回调异常被保存，并在 C 回调返回后重新抛出。
        window->SetEventCallback([](MyEngine::Event&) { throw std::runtime_error("callback-test"); });
        bool caught = false;
        try
        {
            window->SetSize(810, 460);
            for (int i = 0; i < 10; ++i) window->WaitEvents(0.01);
        }
        catch (const std::runtime_error&) { caught = true; }
        if (!caught) throw std::runtime_error("Callback exception not propagated");
        // reset 立即销毁当前窗口，并使 unique_ptr 为空，不必等待作用域结束。
        window.reset();
        // 最后一个窗口已释放，再创建窗口验证 GLFW 能重新初始化。
        auto second = MyEngine::Window::Create({"GLFW reinitialize test", 320, 240, false});
        second->PollEvents();
        second->BeginFrame();
        second->Present();
        MyEngine::Log::Info("Window smoke test passed: context, resize, present, close, cleanup/reinit.");
        return 0;
    }
    catch (const std::exception& exception)
    {
        MyEngine::Log::Error(exception.what());
        return 1;
    }
}
