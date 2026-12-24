#include "RuntimeLayout.h"
#include "FrameDriver.h"
#include "FrameProbe.h"
#include "PhysicsChain.h"
#include <cstring>

namespace RuntimeLayout
{
    namespace
    {
        std::array<Address, calls.size()> sites{};
        Address spawn{};
        FrameRoute::Choice selected{};
        Build currentBuild{};
        FrameRoute::Tail preserved{};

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

        FrameRoute::Bytes Executable(Address address, std::size_t size)
        {
            if (!Inside(REL::Segment::textx, address, size)) return {};
            return { reinterpret_cast<const std::uint8_t*>(address), size };
        }

        FrameRoute::Choice AlternateSite(Build build, FrameRoute::Bytes code, Address start, Address target)
        {
            using namespace FrameRoute;
            if (build != Build::SE || !Inside(REL::Segment::textx, target, 1) ||
                !ExternalCode(Direct(code, start, mainOffset))) return {};
            const auto clear = REL::ID(clearID).address();
            const auto count = REL::ID(countID).address();
            const auto context = REL::ID(contextID).address();
            const auto before = Direct(code, start, clearOffset);
            const auto after = Direct(code, start, countOffset);
            const auto exit = ExitJump(code, start);
            if (exit && !ExternalCode(exit)) return {};
            if ((before != clear && !ExternalCode(before)) || (after != count && !ExternalCode(after)))
                return {};
            return Alternate(build, code, start, target,
                { clear, count, context, Executable(clear, 0x34), Executable(count, 7), exit });
        }

        void DescribeFrame(Build build, const Call& rule, FrameRoute::Bytes code, Address start)
        {
            const std::size_t offset = build == Build::SE ? rule.se : build == Build::AE640 ? rule.ae640 :
                build == Build::AE1170 ? rule.ae1170 : build == Build::AE17 ? rule.ae17 : 0;
            if (!offset) return;
            const auto dest = FrameRoute::Direct(code, start, offset);
            logger::info("[帧诊断] {} {}+{:X}（本体+{:X}），预期 {}，当前 {}",
                rule.name, rule.owner.Id(build), offset, start + offset - REL::Module::get().base(),
                rule.callee.Id(build), FrameRoute::Describe(dest));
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
        currentBuild = build;
        selected = {};
        preserved = {};
        bool pile = true;
        for (std::size_t i = 0; i < calls.size(); ++i) {
            const auto point = static_cast<Point>(i);
            const auto& rule = calls[i];
            const auto start = REL::ID(rule.owner.Id(build)).address();
            const auto target = REL::ID(rule.callee.Id(build)).address();
            const auto code = Function(start);
            sites[i] = Inside(REL::Segment::textx, target, 1) ? Find(point, build, code, start, target) : 0;
            if (point == Point::Frame && !sites[i]) {
                DescribeFrame(build, rule, code, start);
                selected = AlternateSite(build, code, start, target);
                if (selected.site) {
                    std::memcpy(preserved.data(), code.data() + FrameRoute::tailBegin, preserved.size());
                    if (const auto exit = FrameRoute::ExitJump(code, start))
                        logger::info("[帧诊断] +759 已有外部跳转，保留原状，{}", FrameRoute::Describe(exit));
                    sites[i] = selected.site;
                    const bool clear = selected.kind == FrameRoute::Kind::AfterClear;
                    logger::info("[兼容] 主帧 {}+{:X} → {}", rule.owner.Id(build), sites[i] - start,
                                 clear ? FrameRoute::clearID : FrameRoute::countID);
                    logger::info("[帧诊断] 保留 +748 原有调用，{}，只安装一处主帧更新",
                                 clear ? "在相邻清理返回后更新" : "在相邻计数前更新");
                    if (!clear) {
                        logger::info("[帧诊断] +743 当前 {}", FrameRoute::Describe(
                            FrameRoute::Direct(code, start, FrameRoute::clearOffset)));
                    }
                    continue;
                }
            }
            if (!sites[i]) {
                logger::error("[兼容] {} 调用不唯一或不匹配，{} → {}，函数长度 {:X}",
                    rule.name, rule.owner.Id(build), rule.callee.Id(build), code.size());
                if (point >= Point::Visible) pile = false;
                else if (point == Point::Late) DescribeFrame(build, rule, code, start);
            } else {
                if (point == Point::Frame) selected = { FrameRoute::Kind::Original, sites[i], target };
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

namespace FrameRoute
{
    Choice Selected() { return RuntimeLayout::selected; }

    bool ConfirmLate()
    {
        using namespace RuntimeLayout;
        const auto site = Site(Point::Late);
        if (!site) return false;
        const auto& rule = calls[static_cast<std::size_t>(Point::Late)];
        const auto start = REL::ID(rule.owner.Id(currentBuild)).address();
        return Find(Point::Late, currentBuild, Function(start), start,
                    REL::ID(rule.callee.Id(currentBuild)).address()) == site;
    }

    // 预检和实际安装之间可能已经有别的插件写入。禁止沿用失效的入口或自动抢占。
    bool Confirm()
    {
        using namespace RuntimeLayout;
        if (!selected.site) return false;
        const auto start = REL::ID(calls[0].owner.Id(currentBuild)).address();
        const auto target = REL::ID(calls[0].callee.Id(currentBuild)).address();
        const auto code = Function(start);
        if (selected.kind == Kind::Original)
            return selected.target == target && Find(Point::Frame, currentBuild, code, start, target) == selected.site;
        return code.size() == seLength &&
               !std::memcmp(code.data() + tailBegin, preserved.data(), preserved.size()) &&
               AlternateSite(currentBuild, code, start, target) == selected;
    }
}
