#include "FrameRoute.h"

namespace FrameRoute
{
    void Gate::Switch(bool playing)
    {
        auto value = state.load();
        while (!state.compare_exchange_weak(value, Next(value) | (playing ? idle : 0))) {}
    }

    Gate::Ticket Gate::Queue()
    {
        auto value = state.load();
        if (!(value & mask)) return inactive;
        if ((value & mask) != idle) return merged;

        // 只尝试本次派发。切档之后不能把旧输入重新排到新场景。
        const auto ticket = (value & ~mask) | queued;
        return state.compare_exchange_strong(value, ticket) ? ticket : merged;
    }

    bool Gate::Enter(Ticket ticket)
    {
        if ((ticket & mask) != queued) return false;
        const auto busy = (ticket & ~mask) | running;
        return state.compare_exchange_strong(ticket, busy);
    }

    void Gate::Finish(Ticket ticket)
    {
        // 更新中也可能退出或读档，不能清掉下一批已经排好的任务。
        auto busy = (ticket & ~mask) | running;
        state.compare_exchange_strong(busy, Next(ticket) | idle);
    }
}
