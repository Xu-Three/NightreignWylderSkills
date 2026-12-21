#pragma once
// 只用于本插件支持的五个桌面运行时。地址库编号与函数内位置分开验证。
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace PhysicsChain { struct Slot; }

namespace RuntimeLayout
{
    using Address = std::uintptr_t;
    enum class Build { Unknown, SE, AE640, AE1170, GOG, AE17 };

    constexpr Build Select(std::uint32_t runtime)
    {
        switch (runtime) {
        case 0x01050610: return Build::SE;
        case 0x01062800: return Build::AE640;
        case 0x01064920: return Build::AE1170;
        case 0x010649B1: return Build::GOG;  // SKSE 的末位表示商店，地址库文件头仍为 0
        case 0x01070680: return Build::AE17;
        default: return Build::Unknown;
        }
    }

    struct Pair
    {
        std::uint32_t se, ae;
        constexpr auto Id(Build build) const
        {
            return build == Build::Unknown ? 0u : build == Build::SE ? se : ae;
        }
    };

    enum class Point { Frame, Late, Visible, Damage, Weapon, Magnitude, Spawn, Count };
    struct Call
    {
        Pair owner, callee;
        std::uint16_t se, ae640, ae1170, ae17;
        std::uint32_t entry;
        const char* name;

        constexpr bool Accepts(Build build, std::size_t offset) const
        {
            switch (build) {
            case Build::SE: return offset == se;
            case Build::AE640: return offset == ae640;
            case Build::AE1170: return offset == ae1170;
            case Build::AE17: return offset == ae17;
            case Build::GOG: return true;  // 只有地址库，仍须通过边界、目标和指令检查
            default: return false;
            }
        }
    };
    // 四列位置分别来自 1.5.97、1.6.640、1.6.1170、1.7.104 的实际调用。
    // 位置只用于复核，在所属函数内按独立目标和上下文找到唯一指令后才接受。
    inline constexpr std::array<Call, static_cast<std::size_t>(Point::Count)> calls{ {
        { { 35565, 36564 }, { 76765, 78641 }, 0x748, 0xC26, 0xC2B, 0xC3D, 0, "主帧" },
        { { 35565, 36564 }, { 90944, 93519 }, 0x56D, 0x9DC, 0x9DC, 0x9EE, 0, "晚帧" },
        { { 42677, 43849 }, { 42680, 43852 }, 0x38C, 0x3C2, 0x3C2, 0x3C2, 0, "爆炸可见性" },
        { { 42677, 43849 }, { 42835, 44004 }, 0x3D0, 0x406, 0x406, 0x406, 0, "爆炸伤害" },
        { { 42844, 44016 }, { 23073, 23526 }, 0x0A1, 0x096, 0x096, 0x096, 35, "武器增益" },
        { { 33278, 34053 }, { 23073, 23526 }, 0x060, 0x060, 0x060, 0x060, 29, "法术强度" },
        { { 33635, 34413 }, { 42657, 43829 }, 0x186, 0x18C, 0x18C, 0x199, 0, "创建爆炸" }
    } };

    struct VFunc
    {
        Pair table, callee;
        std::size_t slot;
    };
    // 前两张表是两种角色控制器的 SetLinearVelocityImpl，后三张表是地面、空中、起跳。
    inline constexpr std::array<VFunc, 5> physics{ {
        { { 289832, 240560 }, { 77260, 79146 }, 7 },
        { { 289861, 240580 }, { 77318, 79198 }, 7 },
        { { 290362, 240833 }, { 78208, 80106 }, 8 },
        { { 290351, 240826 }, { 78200, 80098 }, 8 },
        { { 290354, 240828 }, { 78204, 80102 }, 8 }
    } };

    // 使用 PE 异常表给出的单个函数区间，解码时不读取区间以外的内存。
    Address Find(Point point, Build build, std::span<const std::uint8_t> code, Address start, Address target);
    bool Prepare(std::uint32_t runtime);
    Address Site(Point point);
    Address Spawn();
    void InspectPhysics(std::size_t index, Build build, PhysicsChain::Slot& slot);
}
