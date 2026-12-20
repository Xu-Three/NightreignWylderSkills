#pragma once
// 只用于本插件支持的五个桌面运行时。地址库编号与函数内位置分开验证。
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace RuntimeLayout
{
    using Address = std::uintptr_t;
    enum class Build { Unknown, SE, AE, GOG, AE17 };

    constexpr Build Select(std::uint32_t runtime)
    {
        switch (runtime) {
        case 0x01050610: return Build::SE;
        case 0x01062800:
        case 0x01064920: return Build::AE;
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
        std::size_t seOffset;
        std::uint32_t entry;
        const char* name;
    };
    // SE 和 1.7 的帧调用另核对实测位置。用函数边界和独立的被调函数编号交叉定位，
    // 不从编号差值或 1.5.97 的函数内位置计算。EP35 / EP29 还要验证实参。
    inline constexpr std::array<Call, static_cast<std::size_t>(Point::Count)> calls{ {
        { { 35565, 36564 }, { 76765, 78641 }, 0x748, 0, "主帧" },
        { { 35565, 36564 }, { 90944, 93519 }, 0x56D, 0, "晚帧" },
        { { 42677, 43849 }, { 42680, 43852 }, 0x38C, 0, "爆炸可见性" },
        { { 42677, 43849 }, { 42835, 44004 }, 0x3D0, 0, "爆炸伤害" },
        { { 42844, 44016 }, { 23073, 23526 }, 0x0A1, 35, "武器增益" },
        { { 33278, 34053 }, { 23073, 23526 }, 0x060, 29, "法术强度" },
        { { 33635, 34413 }, { 42657, 43829 }, 0x186, 0, "创建爆炸" }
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
    bool Prepare(std::uint32_t runtime, bool carry, bool pull);
    Address Site(Point point);
    Address Spawn();
    Address Table(std::size_t index);
}
