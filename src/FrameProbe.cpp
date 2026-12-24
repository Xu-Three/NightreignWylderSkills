#include "FrameProbe.h"
#include "PhysicsChain.h"
#include <windows.h>

namespace FrameRoute
{
    namespace
    {
        bool CodePage(Address address, MEMORY_BASIC_INFORMATION& region)
        {
            if (!address || !VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) ||
                region.State != MEM_COMMIT || (region.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
            const auto access = region.Protect & 0xFF;
            return access == PAGE_EXECUTE || access == PAGE_EXECUTE_READ ||
                access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY;
        }
    }

    bool ExternalCode(Address address)
    {
        MEMORY_BASIC_INFORMATION region{};
        if (!CodePage(address, region)) return false;
        if (region.Type == MEM_PRIVATE) return true;
        MEMORY_BASIC_INFORMATION self{};
        return region.Type == MEM_IMAGE && region.AllocationBase != GetModuleHandleW(nullptr) &&
            VirtualQuery(reinterpret_cast<const void*>(&ExternalCode), &self, sizeof(self)) &&
            region.AllocationBase != self.AllocationBase;
    }

    std::string Describe(Address address)
    {
        MEMORY_BASIC_INFORMATION region{};
        if (!address) return "未识别到直接调用";
        if (!CodePage(address, region)) return "目标页不可执行或不可查询";
        if (region.Type == MEM_IMAGE) return "模块 " + PhysicsChain::Owner(address);
        if (region.Type != MEM_PRIVATE) return "非映像映射区";

        // 仅对可读且完整落在同一页区的 CommonLib 五字节调用中继，静态识别内嵌常量。
        // 不解析其他位移，不访问常量指向的内容，不拿它决定是否安装或作为回调。
        std::array<std::uint8_t, 14> record{};
        const auto offset = address - reinterpret_cast<Address>(region.BaseAddress);
        SIZE_T read{};
        if ((region.Protect & 0xFF) == PAGE_EXECUTE || region.RegionSize < record.size() ||
            offset > region.RegionSize - record.size() ||
            !ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                               record.data(), record.size(), &read) || read != record.size() ||
            record[0] != 0xFF || record[1] != 0x25 || record[2] || record[3] || record[4] || record[5])
            return "匿名执行区，来源未知";
        Address literal{};
        std::memcpy(&literal, record.data() + 6, sizeof(literal));
        return "匿名中继，内嵌地址所属模块 " + PhysicsChain::Owner(literal) + "（仅诊断线索）";
    }
}
