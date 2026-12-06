#pragma once

#include "TrainerCore.hpp"

#include <tlhelp32.h>

#include <algorithm>
#include <stdexcept>

namespace dsr::feature_detail {

inline std::vector<DWORD> ThreadIds(DWORD process) {
    UniqueHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0));
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    if (!snapshot || !Thread32First(snapshot.get(), &entry))
        throw std::runtime_error("暂时无法同步游戏线程，请稍后再试。");
    std::vector<DWORD> ids;
    do {
        if (entry.th32OwnerProcessID == process && entry.th32ThreadID != GetCurrentThreadId())
            ids.push_back(entry.th32ThreadID);
    } while (Thread32Next(snapshot.get(), &entry));
    if (GetLastError() != ERROR_NO_MORE_FILES)
        throw std::runtime_error("暂时无法同步游戏线程，请稍后再试。");
    std::ranges::sort(ids);
    return ids;
}

inline bool SameThreadIds(DWORD process, const std::vector<DWORD>& ids) {
    UniqueHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0));
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    if (!snapshot || !Thread32First(snapshot.get(), &entry)) return false;
    std::size_t found = 0;
    do {
        if (entry.th32OwnerProcessID != process || entry.th32ThreadID == GetCurrentThreadId()) continue;
        if (!std::ranges::binary_search(ids, entry.th32ThreadID)) return false;
        ++found;
    } while (Thread32Next(snapshot.get(), &entry));
    return GetLastError() == ERROR_NO_MORE_FILES && found == ids.size();
}

inline bool OfflineFlagsMatch(const ProcessMemory& memory, Address image) {
    const Address data = memory.ReadPointer(image + Build::DataManager);
    const Address options = memory.ReadPointer(data + Build::NetworkOptions);
    const Address network = memory.ReadPointer(image + Build::NetworkManager);
    const Address login = memory.ReadPointer(image + Build::LoginManager);
    return memory.ReadByte(options + Build::LaunchSetting) == 0
        && memory.ReadByte(network + Build::NetworkEnabled) == 0 && memory.ReadByte(login + Build::LoggedIn) == 0;
}

struct PausedThread {
    UniqueHandle handle;
    PausedThread(PausedThread&&) noexcept = default;
    explicit PausedThread(UniqueHandle thread) : handle(std::move(thread)) {}
    ~PausedThread() { if (handle) ResumeThread(handle.get()); }
};

struct CodeRange {
    Address start;
    std::size_t size;
};

inline std::optional<std::vector<PausedThread>> PauseThreadsOutside(DWORD process, std::span<const CodeRange> ranges) {
    const auto ids = ThreadIds(process);
    std::vector<PausedThread> paused;
    paused.reserve(ids.size());
    for (const auto id : ids) {
        UniqueHandle thread(OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id));
        if (!thread || SuspendThread(thread.get()) == DWORD(-1)) return std::nullopt;
        paused.emplace_back(std::move(thread));
        CONTEXT context{};
        context.ContextFlags = CONTEXT_CONTROL;
        if (!GetThreadContext(paused.back().handle.get(), &context) || std::ranges::any_of(ranges, [&context](CodeRange range) {
            return context.Rip >= range.start && context.Rip - range.start < range.size;
        })) return std::nullopt;
    }
    if (!SameThreadIds(process, ids)) return std::nullopt;
    return paused;
}

inline void WriteInstructions(HANDLE writer, Address address, std::span<const std::uint8_t> bytes) {
    auto* region = reinterpret_cast<void*>(address);
    DWORD original = 0;
    if (!VirtualProtectEx(writer, region, bytes.size(), PAGE_EXECUTE_READWRITE, &original))
        throw std::runtime_error("暂时无法更新游戏指令。");
    DWORD ignored = 0;
    try {
        ProcessMemory::Write(writer, address, bytes);
        if (!FlushInstructionCache(writer, region, bytes.size()))
            throw std::runtime_error("暂时无法同步游戏指令。");
    } catch (...) {
        VirtualProtectEx(writer, region, bytes.size(), original, &ignored);
        throw;
    }
    if (!VirtualProtectEx(writer, region, bytes.size(), original, &ignored))
        throw std::runtime_error("暂时无法恢复游戏指令的内存保护。");
}

template<std::size_t Size>
void UpdateCodeSite(const ProcessMemory& memory, HANDLE writer, Address address,
    const std::array<std::uint8_t, Size>& stock, const std::array<std::uint8_t, Size>& edited, bool enabled) {
    auto actual = stock;
    const auto& desired = enabled ? edited : stock;
    if (!memory.TryRead(address, actual) || (actual != stock && actual != edited))
        throw std::runtime_error("游戏指令与已验证的版本不符。");
    if (actual == desired) return;
    try {
        WriteInstructions(writer, address, desired);
        auto readback = desired;
        if (!memory.TryRead(address, readback) || readback != desired)
            throw std::runtime_error("暂时无法确认游戏指令已更新。");
    } catch (...) {
        try { WriteInstructions(writer, address, actual); }
        catch (...) { /* Retain ownership until the original instructions can be restored. */ }
        throw;
    }
}

}  // namespace dsr::feature_detail
