#include "FeatureState.hpp"
#include "FeatureCodePatch.hpp"

namespace dsr {
namespace {

constexpr Address HitSourceDispatch = 0x3C403D;
constexpr Address UnknownSource = 0x3C4121;
constexpr Address CharacterSource = 0x3C410C;
constexpr Address HitRejected = 0x3C412E;
constexpr std::array<std::uint8_t, 19> StockDispatch{
    0x8B, 0xD0, 0x85, 0xC0, 0x0F, 0x84, 0xDA, 0, 0, 0, 0x83, 0xEA, 0x01, 0x0F, 0x84, 0xBC, 0, 0, 0,
};
constexpr Address LavaBehaviorDispatch = 0x402B77;
constexpr Address ReadLavaBehavior = 0x402B85;
constexpr Address MissingLavaRow = 0x402B8D;
constexpr Address NextLavaEffect = 0x402B9D;
constexpr std::array<std::uint8_t, 14> StockLavaDispatch{
    0x80, 0xB8, 0x56, 0x01, 0x00, 0x00, 0x8E, 0x75, 0x1D, 0x48, 0x85, 0xC0, 0x74, 0x08,
};

extern "C" {
extern const std::uint8_t DsrHitProtectionStart[], DsrHitProtectionAddresses[], DsrHitProtectionEnd[];
extern const std::uint8_t DsrLavaProtectionStart[], DsrLavaProtectionAddresses[], DsrLavaProtectionEnd[];
}

template<std::size_t Size, std::size_t AddressCount>
void UpdateProtectionHook(const ProcessMemory& memory, HANDLE writer, Address image, FeatureState::HitProtection& guard,
    Address entry, const std::array<std::uint8_t, Size>& stock, const std::uint8_t* start,
    const std::uint8_t* pointerTable, const std::uint8_t* end, const std::array<Address, AddressCount>& addresses,
    bool enabled) {
    const Address site = image + entry;
    if ((enabled && guard.installed) || (!enabled && !guard.code)) return;

    if (!guard.code) {
        auto actual = stock;
        if (!memory.TryRead(site, actual) || actual != stock)
            throw std::runtime_error("游戏的命中判定与已验证的版本不符。");

        const auto base = reinterpret_cast<Address>(start);
        const auto size = reinterpret_cast<Address>(end) - base;
        const auto addressesOffset = reinterpret_cast<Address>(pointerTable) - base;
        if (size > 4096 || addressesOffset + sizeof(addresses) != size)
            throw std::runtime_error("无法验证无敌保护程序的布局。");
        std::vector<std::uint8_t> code(start, start + size);
        std::memcpy(code.data() + addressesOffset, addresses.data(), sizeof(addresses));
        void* page = VirtualAllocEx(writer, nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!page) throw std::runtime_error("无法分配无敌保护缓冲区。");
        try {
            ProcessMemory::Write(writer, reinterpret_cast<Address>(page), code);
            DWORD protection{};
            if (!VirtualProtectEx(writer, page, size, PAGE_EXECUTE_READ, &protection)
                || !FlushInstructionCache(writer, page, size))
                throw std::runtime_error("暂时无法同步无敌保护程序。");
            guard = {reinterpret_cast<Address>(page), size};
        } catch (...) {
            VirtualFreeEx(writer, page, 0, MEM_RELEASE);
            throw;
        }
    }

    static_assert(Size >= 14);
    std::array<std::uint8_t, Size> branch{0xFF, 0x25, 0, 0, 0, 0};
    std::memcpy(branch.data() + 6, &guard.code, sizeof(guard.code));
    std::fill(branch.begin() + 14, branch.end(), 0x90);
    const std::array ranges{feature_detail::CodeRange{site, branch.size()},
        feature_detail::CodeRange{guard.code, guard.size}};
    for (int attempt = 0; attempt < 25; ++attempt) {
        if (const auto paused = feature_detail::PauseThreadsOutside(memory.ProcessId(), ranges)) {
            if (enabled && !feature_detail::OfflineFlagsMatch(memory, image))
                throw std::runtime_error("离线会话已变化，请重新启用该功能。");
            feature_detail::UpdateCodeSite(memory, writer, site, stock, branch, enabled);
            if (enabled) {
                guard.installed = true;
            } else {
                VirtualFreeEx(writer, reinterpret_cast<void*>(guard.code), 0, MEM_RELEASE);
                guard = {};
            }
            return;
        }
        Sleep(1);
    }
    throw std::runtime_error("游戏正在处理命中，请稍后重试。");
}

}  // namespace

void FeatureState::Operation::ApplyHitRejection(bool enabled) {
    const std::array addresses{image + Build::WorldManager, image + UnknownSource, image + CharacterSource,
        image + HitSourceDispatch + StockDispatch.size(), image + HitRejected};
    UpdateProtectionHook(memory, writer, image, state.hitProtection, HitSourceDispatch, StockDispatch,
        DsrHitProtectionStart, DsrHitProtectionAddresses, DsrHitProtectionEnd, addresses, enabled);
}

void FeatureState::Operation::ApplyLavaRejection(bool enabled) {
    const std::array addresses{image + Build::WorldManager, image + ReadLavaBehavior,
        image + MissingLavaRow, image + NextLavaEffect};
    UpdateProtectionHook(memory, writer, image, state.lavaProtection, LavaBehaviorDispatch, StockLavaDispatch,
        DsrLavaProtectionStart, DsrLavaProtectionAddresses, DsrLavaProtectionEnd, addresses, enabled);
}

}  // namespace dsr
