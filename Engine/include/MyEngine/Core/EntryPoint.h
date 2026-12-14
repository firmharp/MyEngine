// 文件职责：提供可执行程序的 main 入口，调用客户端实现的 CreateApplication 创建并运行应用。
// 负责启动异常处理与退出码；只能由客户端的一个 cpp 文件包含，避免重复定义入口。

#pragma once

#include <MyEngine/Core/Application.h>
#include <MyEngine/Core/Log.h>

#include <exception>

// 此头文件定义程序入口，只能在客户端的一个 .cpp 中包含。
// pragma once 仅防止同一编译单元重复包含，不能避免跨 .cpp 的 main 重复定义。
int main(int argc, char** argv)
{
    try
    {
        // auto 推导为 unique_ptr<Application>；真实对象可以是 SandboxApplication。
        // 离开作用域（正常返回或异常）时，指针自动销毁应用，无需手动 delete。
        auto application = MyEngine::CreateApplication(argc, argv);
        if (!application)
        {
            MyEngine::Log::Error("CreateApplication returned null");
            return 1;
        }

        // -> 访问所拥有的对象；Run 返回后 application 仍持有它，直到离开作用域。
        application->Run();
        return 0;
    }
    catch (const std::exception& exception)
    {
        MyEngine::Log::Error("Fatal error: ", exception.what());
        return 1;
    }
}
