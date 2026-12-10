#include "log.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>

namespace sl::log {
namespace {
std::atomic<Sink> g_sink{nullptr};
} // namespace

void set_sink(Sink sink) { g_sink = sink; }

void line(const char* fmt, ...)
{
    const Sink sink = g_sink;
    if (!sink) return;
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    sink(buf);
}

} // namespace sl::log
