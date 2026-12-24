#include "FrameDriver.h"
#include "FrameProbe.h"

namespace FrameRoute
{
    namespace
    {
        Choice frame{};
        Address installedTarget{};
        void (*updateSkills)() = nullptr;
        std::atomic<std::uint64_t> updates{};
        thread_local TickGuard guard;

        Address Current(Address site)
        {
            return Direct({ reinterpret_cast<const std::uint8_t*>(site), 5 }, site, 0);
        }

        void Tick()
        {
            updates.fetch_add(1, std::memory_order_relaxed);
            updateSkills();
        }

        // 两处无参调用都是先转发，再更新。带对象的备用调用顺序相反。
        // 每条路径只调用选中位置的原函数，永远不额外调用已被占用的主帧。
        void After()
        {
            reinterpret_cast<void (*)()>(frame.target)();
            guard.Run(Tick);
        }

        void Before(void* object)
        {
            guard.Run(Tick);
            reinterpret_cast<void (*)(void*)>(frame.target)(object);
        }
    }

    bool Install(void (*update)())
    {
        if (!update || frame.site || !Confirm()) {
            logger::error("[兼容] 主帧安装前复核失败，保留当前调用");
            return false;
        }
        frame = Selected();
        updateSkills = update;
        auto& trampoline = SKSE::GetTrampoline();
        if (frame.kind == Kind::BeforeCount) trampoline.write_call<5>(frame.site, Before);
        else trampoline.write_call<5>(frame.site, After);
        installedTarget = Current(frame.site);
        logger::info("[帧诊断] 已安装 本体+{:X}，原目标 本体+{:X}",
                     frame.site - REL::Module::get().base(), frame.target - REL::Module::get().base());
        return true;
    }

    void Report(const char* phase)
    {
        if (!frame.site) return;
        const auto now = Current(frame.site);
        logger::info("[帧诊断] {}，累计更新 {}，入口{}", phase, updates.load(std::memory_order_relaxed),
                     now == installedTarget ? "未变" : "已由后续模块接管或改动");
        if (now != installedTarget) logger::info("[帧诊断] 当前 {}，不重复安装", Describe(now));
    }
}
