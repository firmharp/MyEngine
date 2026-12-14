// 文件职责：提供 Info、Warn、Error 控制台日志接口，支持将多个参数拼接输出。
// 模板写入逻辑与共享互斥锁配合，避免不同线程输出的单条日志互相穿插。

#pragma once

#include <iostream>
#include <mutex>
#include <string_view>
#include <utility>

namespace MyEngine {

// 简单的线程安全控制台日志；模板定义放在头文件供调用方实例化。
class Log
{
public:
    // 参数包支持混合传入字符串、数字等可用 << 输出的值。
    template <typename... Args>
    static void Info(Args&&... args)
    {
        Write("INFO", std::cout, std::forward<Args>(args)...);
    }

    template <typename... Args>
    static void Warn(Args&&... args)
    {
        Write("WARN", std::cout, std::forward<Args>(args)...);
    }

    template <typename... Args>
    static void Error(Args&&... args)
    {
        Write("ERROR", std::cerr, std::forward<Args>(args)...);
    }

private:
    template <typename... Args>
    static void Write(std::string_view level, std::ostream& stream, Args&&... args)
    {
        // 锁对象离开作用域自动解锁，避免多线程日志互相穿插。
        const std::scoped_lock lock(s_Mutex);
        stream << '[' << level << "] ";
        // 折叠表达式依次输出参数；forward 保留参数原本的值类别。
        (stream << ... << std::forward<Args>(args));
        stream << '\n';
    }

    static std::mutex s_Mutex;
};

} // namespace MyEngine
