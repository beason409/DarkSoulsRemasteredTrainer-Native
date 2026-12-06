#include "FeatureState.hpp"
#include "FeatureCodePatch.hpp"
#include "LootAwardPlan.hpp"

#include <tlhelp32.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace dsr {
namespace {

using feature_detail::CodeRange;
using feature_detail::OfflineFlagsMatch;
using feature_detail::PauseThreadsOutside;
using feature_detail::WriteInstructions;
using feature_detail::ReadAt;

extern "C" {
extern const std::uint8_t DsrLootStubStart[], DsrLootLookup[], DsrLootDispatch[], DsrLootStubParams[], DsrLootStubEnd[];
extern const std::uint8_t DsrLootDispatchEnd[], DsrLootDispatchUnwind[], DsrLootRegister[], DsrLootUnregister[];
extern const std::uint8_t DsrLootLookupFallback[], DsrLootLookupFallbackEnd[], DsrLootLookupFallbackUnwind[];
}

constexpr Address Lookup = 0x52C980;
constexpr Address Dispatch = 0x3F4F30;
constexpr std::array<std::uint8_t, 15> StockLookup{0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74,
    0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20};
constexpr std::array<std::uint8_t, 16> StockDispatch{0x80, 0x3D, 0x8D, 0x51, 0x88, 0x01, 0x00, 0x74,
    0x0C, 0x84, 0xD2, 0x74, 0x08, 0x49, 0x8B, 0xD0};
constexpr int ItemLotBytes = 0x3C030;

struct LootControl {
    int enabled, inFlight;
    std::uint32_t entryCount, rowCount;
    Address entries, rows;
};
static_assert(sizeof(LootControl) == 32 && offsetof(LootControl, entries) == 16);

struct LootUnwind {
    Address base, add, remove;
    std::array<RUNTIME_FUNCTION, 2> records;
};
static_assert(offsetof(LootUnwind, records) == 24);

Address ReadItemLotTable(const ProcessMemory& memory, Address image) {
    const Address manager = memory.ReadPointer(image + 0x1C7E000);
    return memory.ReadPointer(memory.ReadPointer(manager + 0x570) + 0x38);
}

std::span<const std::uint8_t> Bytes(const auto& value) {
    return {reinterpret_cast<const std::uint8_t*>(&value), sizeof(value)};
}

std::size_t StubOffset(const std::uint8_t* label) {
    return reinterpret_cast<Address>(label) - reinterpret_cast<Address>(DsrLootStubStart);
}

std::array<Address, 2> RemoteUnwindFunctions(DWORD process) {
    const HMODULE localModule = GetModuleHandleW(L"ntdll.dll");
    const auto add = GetProcAddress(localModule, "RtlAddFunctionTable");
    const auto remove = GetProcAddress(localModule, "RtlDeleteFunctionTable");
    UniqueHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, process));
    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    if (add && remove && snapshot && Module32FirstW(snapshot.get(), &module)) {
        do {
            if (_wcsicmp(module.szModule, L"ntdll.dll") != 0) continue;
            const auto local = reinterpret_cast<Address>(localModule);
            const auto remote = reinterpret_cast<Address>(module.modBaseAddr);
            const auto addOffset = reinterpret_cast<Address>(add) - local;
            const auto removeOffset = reinterpret_cast<Address>(remove) - local;
            if (addOffset < module.modBaseSize && removeOffset < module.modBaseSize)
                return {remote + addOffset, remote + removeOffset};
        } while (Module32NextW(snapshot.get(), &module));
    }
    throw std::runtime_error("暂时无法验证游戏掉落程序的异常恢复接口。");
}

void SetLootUnwind(const ProcessMemory& memory, FeatureState::LootAwardOverride& patch, bool enabled) {
    if (patch.unwindThread) {
        if (WaitForSingleObject(patch.unwindThread.get(), 500) != WAIT_OBJECT_0)
            throw std::runtime_error("游戏还在更新掉落程序，请稍后重试。");
        DWORD result = 0;
        if (!GetExitCodeThread(patch.unwindThread.get(), &result))
            throw std::runtime_error("暂时无法确认掉落程序的异常恢复状态。");
        patch.unwindThread = UniqueHandle{};
        if ((result & 0xFF) != 1)
            throw std::runtime_error("游戏未能更新掉落程序的异常恢复信息。");
        patch.unwindRegistered = patch.registeringUnwind;
    }
    if (patch.unwindRegistered == enabled) return;
    auto process = memory.Open(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION
        | PROCESS_VM_WRITE | PROCESS_VM_READ);
    const auto entry = patch.code + StubOffset(enabled ? DsrLootRegister : DsrLootUnregister);
    patch.unwindThread = UniqueHandle(CreateRemoteThread(process.get(), nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(entry), reinterpret_cast<void*>(patch.control + sizeof(LootControl)), 0, nullptr));
    if (!patch.unwindThread) throw std::runtime_error("暂时无法更新掉落程序的异常恢复信息。");
    patch.registeringUnwind = enabled;
    SetLootUnwind(memory, patch, enabled);
}

template<std::size_t Size>
std::array<std::uint8_t, Size> BranchTo(Address target) {
    std::array<std::uint8_t, Size> branch{};
    branch[0] = 0xFF;
    branch[1] = 0x25;
    std::memcpy(branch.data() + 6, &target, sizeof(target));
    std::fill(branch.begin() + 14, branch.end(), 0x90);
    return branch;
}

template<std::size_t Size>
void UpdateSite(const ProcessMemory& memory, HANDLE writer, Address address,
    const std::array<std::uint8_t, Size>& stock, Address target, bool enabled) {
    const auto edited = BranchTo<Size>(target);
    auto actual = stock;
    if (!memory.TryRead(address, actual) || (actual != stock && actual != edited))
        throw std::runtime_error("游戏的掉落判定与已验证的版本不符。");
    const auto& desired = enabled ? edited : stock;
    if (actual == desired) return;
    try {
        WriteInstructions(writer, address, desired);
        auto readback = desired;
        if (!memory.TryRead(address, readback) || readback != desired)
            throw std::runtime_error("暂时无法确认游戏的掉落判定已更新。");
    } catch (...) {
        try { WriteInstructions(writer, address, actual); }
        catch (...) { /* Keep the buffer alive until both sites can be restored. */ }
        throw;
    }
}

void UpdateLootSites(const ProcessMemory& memory, HANDLE writer, Address image,
    const FeatureState::LootAwardOverride& patch, bool enabled) {
    // Stop new award-all requests before retiring the private rows. An
    // in-flight request keeps access to its remaining rows until it returns.
    if (!enabled) ProcessMemory::WriteInt32(writer, patch.control, 0);
    const std::array protectedRanges{CodeRange{image + Lookup, StockLookup.size()},
        CodeRange{image + Dispatch, StockDispatch.size()}, CodeRange{patch.code, patch.codeSize}};
    for (int attempt = 0; attempt < 40; ++attempt) {
        int inFlight = 0;
        if (!memory.TryReadInt32(patch.control + offsetof(LootControl, inFlight), inFlight))
            throw std::runtime_error("暂时无法读取掉落判定状态。");
        if (!inFlight) {
            const auto paused = PauseThreadsOutside(memory.ProcessId(), protectedRanges);
            if (paused
                && memory.TryReadInt32(patch.control + offsetof(LootControl, inFlight), inFlight) && !inFlight) {
                if (enabled && (!OfflineFlagsMatch(memory, image) || ReadItemLotTable(memory, image) != patch.table))
                    throw std::runtime_error("离线会话或掉落参数已变化，请重新启用功能。");
                UpdateSite(memory, writer, image + Lookup, StockLookup, patch.code + StubOffset(DsrLootLookup), enabled);
                UpdateSite(memory, writer, image + Dispatch, StockDispatch, patch.code + StubOffset(DsrLootDispatch), enabled);
                if (enabled) ProcessMemory::WriteInt32(writer, patch.control, 1);
                return;
            }
        }
        Sleep(1);
    }
    throw std::runtime_error("游戏正在处理掉落，请稍后重试。");
}

void AllocateLootPlan(const ProcessMemory& memory, HANDLE writer, Address image, Address table,
    FeatureState::LootAwardOverride& patch) {
    std::array<std::uint8_t, StockLookup.size()> lookup{};
    std::array<std::uint8_t, StockDispatch.size()> dispatch{};
    if (!memory.TryRead(image + Lookup, lookup) || lookup != StockLookup
        || !memory.TryRead(image + Dispatch, dispatch) || dispatch != StockDispatch)
        throw std::runtime_error("游戏的掉落判定与已验证的版本不符。");

    std::vector<std::uint8_t> original(ItemLotBytes);
    if (!memory.TryRead(table, original) || ReadAt<std::uint16_t>(original, 0xA) != 1536
        || ReadItemLotTable(memory, image) != table)
        throw std::runtime_error("暂时无法验证游戏的掉落参数表。");
    const auto plan = BuildLootAwardPlan(original);
    const auto entryBytes = plan.entries.size() * sizeof(LootLookupEntry);
    const auto rowBytes = plan.rows.size() * sizeof(LootSidecarRow);
    const auto codeSize = StubOffset(DsrLootStubEnd);
    const auto paramOffset = StubOffset(DsrLootStubParams);
    if (codeSize > 4096 || paramOffset + sizeof(Address) * 9 != codeSize)
        throw std::runtime_error("无法验证掉落程序的布局。");
    std::vector<std::uint8_t> code(codeSize);
    std::memcpy(code.data(), DsrLootStubStart, code.size());

    const auto unwindFunctions = RemoteUnwindFunctions(memory.ProcessId());
    void* dataPage = VirtualAllocEx(writer, nullptr, sizeof(LootControl) + sizeof(LootUnwind) + entryBytes + rowBytes,
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    void* codePage = VirtualAllocEx(writer, nullptr, codeSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    try {
        if (!dataPage || !codePage) throw std::runtime_error("无法分配游戏的掉落结果缓冲区。");
        const Address control = reinterpret_cast<Address>(dataPage);
        const Address remoteCode = reinterpret_cast<Address>(codePage);
        const auto entryCount = static_cast<std::uint32_t>(plan.entries.size());
        const auto rowCount = static_cast<std::uint32_t>(plan.rows.size());
        const Address entries = control + sizeof(LootControl) + sizeof(LootUnwind);
        const LootControl settings{0, 0, entryCount, rowCount, entries, entries + entryBytes};
        const LootUnwind unwind{remoteCode, unwindFunctions[0], unwindFunctions[1], {{
            {static_cast<DWORD>(StubOffset(DsrLootLookupFallback)), static_cast<DWORD>(StubOffset(DsrLootLookupFallbackEnd)),
                static_cast<DWORD>(StubOffset(DsrLootLookupFallbackUnwind))},
            {static_cast<DWORD>(StubOffset(DsrLootDispatch)), static_cast<DWORD>(StubOffset(DsrLootDispatchEnd)),
                static_cast<DWORD>(StubOffset(DsrLootDispatchUnwind))},
        }}};
        const std::array<Address, 9> params{control, image + Lookup + StockLookup.size(), image + 0x3F54EE,
            image + 0x3F5F1E, image + 0x3F5A69, image + 0x3F6469, image + 0x1C7A0C4, image + 0x3F5360,
            image + 0x3F5D90};
        std::memcpy(code.data() + paramOffset, params.data(), sizeof(params));
        ProcessMemory::Write(writer, control, Bytes(settings));
        ProcessMemory::Write(writer, control + sizeof(LootControl), Bytes(unwind));
        ProcessMemory::Write(writer, settings.entries, {reinterpret_cast<const std::uint8_t*>(plan.entries.data()), entryBytes});
        ProcessMemory::Write(writer, settings.rows, {reinterpret_cast<const std::uint8_t*>(plan.rows.data()), rowBytes});
        ProcessMemory::Write(writer, remoteCode, code);
        DWORD ignored = 0;
        if (!VirtualProtectEx(writer, codePage, codeSize, PAGE_EXECUTE_READ, &ignored)
            || !FlushInstructionCache(writer, codePage, codeSize))
            throw std::runtime_error("暂时无法同步游戏的掉落程序。");
        patch.table = table;
        patch.code = remoteCode;
        patch.control = control;
        patch.codeSize = codeSize;
    } catch (...) {
        if (codePage) VirtualFreeEx(writer, codePage, 0, MEM_RELEASE);
        if (dataPage) VirtualFreeEx(writer, dataPage, 0, MEM_RELEASE);
        throw;
    }
}

}  // namespace

void FeatureState::Operation::ApplyLootAwardAll(bool enabled) {
    auto& patch = state.lootAward;
    if (!enabled) {
        if (!patch.code) return;
        patch.applied = false;
        UpdateLootSites(memory, writer, image, patch, false);
        SetLootUnwind(memory, patch, false);
        VirtualFreeEx(writer, reinterpret_cast<void*>(patch.code), 0, MEM_RELEASE);
        VirtualFreeEx(writer, reinterpret_cast<void*>(patch.control), 0, MEM_RELEASE);
        patch = LootAwardOverride{};
        return;
    }

    const Address table = ReadItemLotTable(memory, image);
    if (patch.applied && patch.table == table) return;
    ApplyLootAwardAll(false);
    AllocateLootPlan(memory, writer, image, table, patch);
    SetLootUnwind(memory, patch, true);
    if (session.ReadState().mode != SessionMode::Offline || ReadItemLotTable(memory, image) != table)
        throw std::runtime_error("离线会话或掉落参数已变化，请重新启用功能。");
    UpdateLootSites(memory, writer, image, patch, true);
    patch.applied = true;
}

}  // namespace dsr
