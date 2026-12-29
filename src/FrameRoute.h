#pragma once
#include <atomic>
#include <cstdint>

namespace FrameRoute
{
    // 消息线程切换存档时使旧任务失效。低两位标记状态，高位区分不同批次。
    class Gate
    {
    public:
        using Ticket = std::uint64_t;
        static constexpr Ticket inactive = 0;
        static constexpr Ticket merged = 1;

        void Switch(bool playing);
        Ticket Queue();
        bool Enter(Ticket ticket);
        void Finish(Ticket ticket);

    private:
        static constexpr Ticket mask = 3, idle = 1, queued = 2, running = 3;
        static constexpr Ticket Next(Ticket value) { return (value & ~mask) + 4; }
        std::atomic<Ticket> state{ 0 };
    };
}
