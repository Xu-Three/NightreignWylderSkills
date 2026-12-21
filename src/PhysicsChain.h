#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace PhysicsChain
{
    using Address = std::uintptr_t;
    struct Slot
    {
        Address* cell{};
        Address original{};
        Address previous{};
        std::string owner;
        const char* error{};
    };

    // 速度两个入口、地面、空中、起跳。后两项由惯性和自拉共用。
    using Slots = std::array<Slot, 5>;
    using Hooks = std::array<Address, 5>;
    struct Mode
    {
        bool carry{};
        bool pull{};
    };

    bool Inspect(Slot& slot);
    Mode Install(Slots& slots, const Hooks& hooks, Mode requested);
    std::string Owner(Address address);

    // 外层插件若通过当前虚表重新分派同一个槽，只执行一次原版，不重复计算位移。
    template <std::size_t Index>
    struct Dispatch
    {
        static inline thread_local bool busy = false;
        template <class Function, class... Args>
        static bool Call(const Slot& slot, Args&&... args)
        {
            if (slot.previous == slot.original) {
                reinterpret_cast<Function>(slot.original)(args...);
                return true;
            }
            if (busy) {
                reinterpret_cast<Function>(slot.original)(args...);
                return false;
            }
            struct Guard
            {
                Guard() { busy = true; }
                ~Guard() { busy = false; }
            } guard;
            reinterpret_cast<Function>(slot.previous)(args...);
            return true;
        }
    };
}
