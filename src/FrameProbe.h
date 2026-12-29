#pragma once
#include <atomic>
#include <cstdint>

namespace FrameRoute
{
    struct Stats
    {
        std::atomic<std::uint64_t> scheduled{}, direct{}, queued{}, empty{}, merged{}, stale{}, updates{};
        void Log(const char* phase) const;
    };
}
