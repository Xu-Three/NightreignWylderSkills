#include "FrameDriver.h"
#include "FrameProbe.h"
#include "FrameRoute.h"

namespace FrameRoute
{
    namespace
    {
        Gate gate;
        Stats stats;
        void (*updateSkills)() = nullptr;

        void Run(Gate::Ticket ticket)
        {
            if (!gate.Enter(ticket)) {
                ++stats.stale;
                return;
            }
            const auto count = ++stats.updates;
            updateSkills();
            gate.Finish(ticket);
            if (count == 1 || count == 120) stats.Log("主线程任务");
        }
    }

    bool Install(void (*update)())
    {
        if (!update || updateSkills || !SKSE::GetTaskInterface()) return false;
        updateSkills = update;
        logger::info("[帧诊断] 输入派发 → SKSE 主线程任务，未挂接主循环");
        return true;
    }

    void Begin() { gate.Switch(updateSkills != nullptr); }
    void Stop() { gate.Switch(false); }
    void Report(const char* phase) { stats.Log(phase); }

    void Pulse(bool empty)
    {
        const auto ticket = gate.Queue();
        if (ticket == Gate::inactive) return;
        if (ticket == Gate::merged) {
            ++stats.merged;
            return;
        }
        ++stats.queued;
        if (empty) ++stats.empty;
        // 每次输入派发最多挂起一次任务。不能在任务里自行续排，SKSE 会在同一轮清空队列。
        SKSE::GetTaskInterface()->AddTask([ticket] { Run(ticket); });
    }
}
