#pragma once
#include "RuntimeLayout.h"
#include <cstring>

// 只选择本体仍直达的调用。其他插件先写入的入口由游戏照常执行，不作为函数指针使用。
namespace FrameRoute
{
    using RuntimeLayout::Address;
    using Bytes = std::span<const std::uint8_t>;
    enum class Kind { None, Original, AfterClear, BeforeCount };

    struct Choice
    {
        Kind kind{};
        Address site{};
        Address target{};
        bool operator==(const Choice&) const = default;
    };

    // 以下两个备用位置只在 1.5.97 的同一个函数尾部验证过。
    constexpr std::size_t mainOffset = RuntimeLayout::calls[0].se;
    constexpr std::size_t clearOffset = mainOffset - 5;
    constexpr std::size_t countOffset = mainOffset + 12;
    constexpr std::size_t exitOffset = countOffset + 5;
    constexpr std::size_t tailBegin = mainOffset - 10;
    constexpr std::size_t seLength = 0x764;
    using Tail = std::array<std::uint8_t, seLength - tailBegin>;
    constexpr std::uint32_t clearID = 21400, countID = 100571, contextID = 528150;
    struct Neighbors
    {
        Address clear{};
        Address count{};
        Address context{};
        Bytes clearCode;
        Bytes countCode;
        Address verifiedExit{};
    };
    Address Direct(Bytes code, Address start, std::size_t offset);
    Address ExitJump(Bytes code, Address start);
    Choice Alternate(RuntimeLayout::Build build, Bytes code, Address start, Address original,
                     const Neighbors& neighbors);

    // 同一线程处理技能时发生嵌套更新，仍保留每层的引擎调用，只合并技能部分。
    struct TickGuard
    {
        bool active{};
        template <class F>
        void Run(F tick)
        {
            if (active) return;
            active = true;
            struct Scope { bool& value; ~Scope() { value = false; } } scope{ active };
            tick();
        }
    };
}
