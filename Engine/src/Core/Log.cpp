// 文件职责：定义 Log 使用的唯一共享互斥锁实例。
// 具体日志模板位于 Log.h，此文件确保各编译单元使用同一把锁而不重复定义静态成员。

#include <MyEngine/Core/Log.h>

namespace MyEngine {

// 静态成员只在一个 .cpp 中定义，所有日志调用共享同一把锁。
std::mutex Log::s_Mutex;

} // namespace MyEngine
