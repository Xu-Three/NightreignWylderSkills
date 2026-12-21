// 只在加载阶段查模块、验证原始槽和安装。运行中的物理回调只读已保存的目标。
#include "PhysicsChain.h"
#include <windows.h>

namespace PhysicsChain
{
    namespace
    {
        HMODULE Module(Address address)
        {
            HMODULE mod{};
            if (address) GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(address), &mod);
            return mod;
        }

        std::wstring FileName(HMODULE mod)
        {
            std::wstring path(32768, L'\0');
            const auto n = GetModuleFileNameW(mod, path.data(), static_cast<DWORD>(path.size()));
            if (!n || n >= path.size()) return {};
            path.resize(n);
            return path;
        }

        bool Page(Address address, HMODULE image, bool code)
        {
            MEMORY_BASIC_INFORMATION region{};
            if (!image || !VirtualQuery(reinterpret_cast<void*>(address), &region, sizeof(region)) ||
                region.AllocationBase != image || region.State != MEM_COMMIT || region.Type != MEM_IMAGE ||
                (region.Protect & PAGE_GUARD)) return false;
            const auto access = region.Protect & 0xFF;
            if (code) return access == PAGE_EXECUTE_READ || access == PAGE_EXECUTE ||
                (image == GetModuleHandleW(nullptr) &&
                    (access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY));
            return access == PAGE_READONLY || access == PAGE_READWRITE || access == PAGE_WRITECOPY;
        }

        // 只有槽已变更时才读取进程自身的程序文件。按节表把槽位换回文件位置，
        // 用首选基址消除重定位。地址库、磁盘原指向和内存槽必须属于同一位置。
        bool OriginalOnDisk(const Slot& slot, HMODULE game)
        {
            const auto base = reinterpret_cast<Address>(game);
            const auto rva = reinterpret_cast<Address>(slot.cell) - base;
            HANDLE file = CreateFileW(FileName(game).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return false;
            struct Close { HANDLE h; ~Close() { CloseHandle(h); } } close{ file };
            const auto read = [file](LONGLONG pos, auto& value) {
                LARGE_INTEGER offset{};
                offset.QuadPart = pos;
                DWORD bytes{};
                return SetFilePointerEx(file, offset, nullptr, FILE_BEGIN) &&
                    ReadFile(file, &value, sizeof(value), &bytes, nullptr) && bytes == sizeof(value);
            };
            // 内存中的 ImageBase 可能已被加载器重定位，必须从同一文件读取首选基址。
            IMAGE_DOS_HEADER dos{};
            IMAGE_NT_HEADERS64 nt{};
            if (!read(0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 ||
                !read(dos.e_lfanew, nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
                nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
                nt.FileHeader.SizeOfOptionalHeader != sizeof(nt.OptionalHeader) ||
                nt.FileHeader.NumberOfSections > 96 || rva >= nt.OptionalHeader.SizeOfImage) return false;
            const auto start = static_cast<LONGLONG>(dos.e_lfanew) + sizeof(nt);
            for (unsigned i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
                IMAGE_SECTION_HEADER section{};
                if (!read(start + i * sizeof(section), section)) return false;
                if (rva < section.VirtualAddress || section.SizeOfRawData < sizeof(Address)) continue;
                const auto delta = rva - section.VirtualAddress;
                if (delta > section.SizeOfRawData - sizeof(Address)) continue;
                Address saved{};
                return read(section.PointerToRawData + delta, saved) &&
                    saved == nt.OptionalHeader.ImageBase + (slot.original - base);
            }
            return false;
        }

        bool External(const Slot& slot, HMODULE game)
        {
            const auto image = Module(slot.previous);
            if (!image || image == game || image == Module(reinterpret_cast<Address>(&Inspect)) ||
                image == GetModuleHandleW(L"NightreignHookJumpInertia.dll") ||
                !Page(slot.previous, image, true) ||
                (!GetProcAddress(image, "SKSEPlugin_Load") && !GetProcAddress(image, "SKSEPlugin_Preload"))) return false;
            // 不猜测匿名跳板、函数中段和缺少边界证据的叶函数。
            DWORD64 base = 0;
            const auto* fn = RtlLookupFunctionEntry(slot.previous, &base, nullptr);
            return fn && base == reinterpret_cast<Address>(image) && base + fn->BeginAddress == slot.previous &&
                fn->EndAddress > fn->BeginAddress && Page(base + fn->EndAddress - 1, image, true);
        }

        enum class Change { ok, unchanged, protection };
        Change Replace(Slot& slot, Address expected, Address next)
        {
            DWORD old{};
            if (!VirtualProtect(slot.cell, sizeof(Address), PAGE_READWRITE, &old)) {
                slot.error = "无法临时写入虚表";
                return Change::unchanged;
            }
            auto* before = InterlockedCompareExchangePointer(reinterpret_cast<void* volatile*>(slot.cell),
                reinterpret_cast<void*>(next), reinterpret_cast<void*>(expected));
            DWORD ignored{};
            const bool restored = VirtualProtect(slot.cell, sizeof(Address), old, &ignored);
            const bool swapped = reinterpret_cast<Address>(before) == expected;
            if (!restored) slot.error = "恢复虚表页保护失败";
            else if (!swapped) slot.error = "槽位已再次变化，保留后来的入口";
            if (!swapped) return Change::unchanged;
            return restored ? Change::ok : Change::protection;
        }

        // 一组全部就绪才开启效果。竞争时只撤回仍属于自己的写入。
        bool Group(Slots& slots, const Hooks& hooks, unsigned first, unsigned end)
        {
            for (auto i = first; i < end; ++i) {
                if (!slots[i].cell || !slots[i].previous || slots[i].error || !hooks[i]) return false;
            }
            for (auto i = first; i < end; ++i) {
                auto& s = slots[i];
                const auto result = Replace(s, s.previous, hooks[i]);
                if (result == Change::ok) continue;
                auto count = i + (result == Change::protection ? 1u : 0u);
                while (count > first) {
                    auto& undo = slots[--count];
                    Replace(undo, hooks[count], undo.previous);
                }
                return false;
            }
            return true;
        }
    }

    std::string Owner(Address address)
    {
        const auto image = Module(address);
        if (!image) return "未知模块";
        const auto path = FileName(image);
        const auto name = path.substr(path.find_last_of(L"\\/") + 1);
        char buffer[1024]{};
        if (!WideCharToMultiByte(CP_UTF8, 0, name.c_str(), -1, buffer, sizeof(buffer), nullptr, nullptr))
            return "无法读取模块名";
        return buffer;
    }

    bool Inspect(Slot& slot)
    {
        auto reject = [&](const char* reason) { slot.error = reason; return false; };
        const auto game = GetModuleHandleW(nullptr);
        const auto cell = reinterpret_cast<Address>(slot.cell);
        if (!cell || cell % alignof(Address) || !Page(cell, game, false) || !Page(slot.original, game, true))
            return reject("本体槽或原函数内存不符");
        slot.previous = *slot.cell;
        if (slot.previous == slot.original) return true;
        slot.owner = Owner(slot.previous);
        if (!OriginalOnDisk(slot, game)) return reject("磁盘原指向校验失败");
        if (!External(slot, game)) return reject("无法确认是可串接的 SKSE 函数入口");
        return true;
    }

    Mode Install(Slots& slots, const Hooks& hooks, Mode requested)
    {
        bool pull = requested.pull;
        for (unsigned i = 0; i < 3; ++i) pull = pull && slots[i].cell && !slots[i].error;
        if ((!requested.carry && !pull) || !Group(slots, hooks, 3, 5)) return {};
        if (pull && !Group(slots, hooks, 0, 3)) {
            pull = false;
            if (!requested.carry) {
                for (unsigned i : { 4u, 3u }) Replace(slots[i], hooks[i], slots[i].previous);
            }
        }
        return { requested.carry, pull };
    }
}
