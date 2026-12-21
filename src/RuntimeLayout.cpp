#include "RuntimeLayout.h"
#include "PhysicsChain.h"
#include <cstring>

namespace RuntimeLayout
{
    namespace
    {
        std::array<Address, calls.size()> sites{};
        Address spawn{};

        bool Inside(REL::Segment::Name name, Address address, std::size_t size)
        {
            const auto section = REL::Module::get().segment(name);
            return section.address() && address >= section.address() && size <= section.size() &&
                address - section.address() <= section.size() - size;
        }

        std::span<const std::uint8_t> Function(Address address)
        {
            if (!Inside(REL::Segment::textx, address, 1)) return {};
            DWORD64 image = 0;
            const auto* fn = RtlLookupFunctionEntry(address, &image, nullptr);
            if (!fn || image != REL::Module::get().base() || image + fn->BeginAddress != address ||
                fn->EndAddress <= fn->BeginAddress) return {};
            const auto size = fn->EndAddress - fn->BeginAddress;
            if (!Inside(REL::Segment::textx, address, size)) return {};
            return { reinterpret_cast<const std::uint8_t*>(address), size };
        }

        // 仅记录 Steam 已确认位置的直接调用目标。绝不通过改写后的入口安装帧回调。
        void DescribeFrame(Build build, const Call& rule, std::span<const std::uint8_t> code)
        {
            const std::size_t offset = build == Build::SE ? rule.se : build == Build::AE640 ? rule.ae640 :
                build == Build::AE1170 ? rule.ae1170 : build == Build::AE17 ? rule.ae17 : 0;
            if (!offset || offset + 5 > code.size() || code[offset] != 0xE8) return;
            std::int32_t delta{};
            std::memcpy(&delta, code.data() + offset + 1, sizeof(delta));
            const auto dest = reinterpret_cast<Address>(code.data() + offset + 5) + delta;
            logger::warn("[兼容] {} +{:X} 直接目标所在模块 {}，未跟随跳板", rule.name, offset, PhysicsChain::Owner(dest));
        }
    }

    void InspectPhysics(std::size_t index, Build build, PhysicsChain::Slot& slot)
    {
        const auto& row = physics[index];
        const auto table = REL::ID(row.table.Id(build)).address();
        const auto target = REL::ID(row.callee.Id(build)).address();
        if (!Inside(REL::Segment::rdata, table, (row.slot + 1) * sizeof(Address)) ||
            !Inside(REL::Segment::textx, target, 1)) {
            slot.error = "地址库指向本体预期节区以外";
            return;
        }
        slot.cell = reinterpret_cast<Address*>(table + row.slot * sizeof(Address));
        slot.original = target;
        PhysicsChain::Inspect(slot);
    }

    bool Prepare(std::uint32_t runtime)
    {
        const auto build = Select(runtime);
        const auto& exe = REL::Module::get();
        if (build == Build::Unknown || exe.version().pack() != (runtime & ~0xFu) ||
            REL::Module::IsAE() != (build != Build::SE)) {
            logger::error("[兼容] SKSE 运行时 {:08X} 与本体 {} 不匹配", runtime, exe.version().string("."));
            return false;
        }
        logger::info("[兼容] 本体 {}，SKSE 运行时 {:08X}", exe.version().string("."), runtime);
        bool pile = true;
        for (std::size_t i = 0; i < calls.size(); ++i) {
            const auto point = static_cast<Point>(i);
            const auto& rule = calls[i];
            const auto start = REL::ID(rule.owner.Id(build)).address();
            const auto target = REL::ID(rule.callee.Id(build)).address();
            const auto code = Function(start);
            sites[i] = Inside(REL::Segment::textx, target, 1) ? Find(point, build, code, start, target) : 0;
            if (!sites[i]) {
                logger::error("[兼容] {} 调用不唯一或不匹配，{} → {}，函数长度 {:X}",
                    rule.name, rule.owner.Id(build), rule.callee.Id(build), code.size());
                if (point >= Point::Visible) pile = false;
                else DescribeFrame(build, rule, code);
            } else {
                logger::info("[兼容] {} {}+{:X} → {}", rule.name, rule.owner.Id(build),
                    sites[i] - start, rule.callee.Id(build));
                if (point == Point::Spawn) spawn = target;
            }
        }
        if (!Site(Point::Frame)) return false;
        if (!Site(Point::Late) || Site(Point::Late) >= Site(Point::Frame)) {
            sites[static_cast<std::size_t>(Point::Late)] = 0;
            logger::warn("[兼容] 晚帧校验未通过，仅保留主帧钩索刷新");
        }
        if (!pile || Site(Point::Visible) >= Site(Point::Damage)) {
            spawn = 0;
            logger::error("[兼容] 五处桩柱调用未全部通过，关闭桩柱施放，保留钩爪");
        }
        return true;
    }

    Address Site(Point point) { return sites[static_cast<std::size_t>(point)]; }
    Address Spawn() { return spawn; }
}
