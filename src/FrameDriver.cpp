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

        // 只在已经执行过有效 SKSE 游戏任务的同一线程内直接更新。
        // 线程退出时标志自动消失，避免线程编号复用。其他线程仍只提交任务。
        thread_local bool taskThread = false;
        thread_local bool updating = false;

        void Run(Gate::Ticket ticket)
        {
            if (!gate.Enter(ticket)) {
                ++stats.stale;
                return;
            }
            taskThread = true;
            updating = true;
            const auto count = ++stats.updates;
            updateSkills();
            updating = false;
            gate.Finish(ticket);
            if (count == 1) stats.Log("主线程任务已确认");
            if (count == 120) stats.Log("输入派发");
        }
    }

    bool Install(void (*update)())
    {
        if (!update || updateSkills || !SKSE::GetTaskInterface()) return false;
        updateSkills = update;
        logger::info("[帧诊断] SKSE 任务确认主线程，输入同线程直达，异线程排队，未挂接主循环");
        return true;
    }

    void Begin() { gate.Switch(updateSkills != nullptr); }
    void Stop() { gate.Switch(false); }
    void Report(const char* phase) { stats.Log(phase); }

    void Pulse(bool empty)
    {
        // 更新中可能切档并收到嵌套输入。即使已切换到新存档，也等下一次正常派发。
        if (updating) {
            ++stats.merged;
            return;
        }
        const auto ticket = gate.Queue();
        if (ticket == Gate::inactive) return;
        if (ticket == Gate::merged) {
            ++stats.merged;
            return;
        }
        ++stats.scheduled;
        if (empty) ++stats.empty;
        if (taskThread) {
            ++stats.direct;
            Run(ticket);
            return;
        }
        // 任务间隔可能长于一帧。只用于首次确认或异线程派发，绝不自行续排。
        ++stats.queued;
        SKSE::GetTaskInterface()->AddTask([ticket] { Run(ticket); });
    }
}
