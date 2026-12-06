#include "FeatureState.hpp"

#include <exception>

namespace dsr {
namespace {

struct Jump {
    Address rva;
    std::array<std::uint8_t, 2> original;
    std::array<std::uint8_t, 2> maximum;
};

// Both the status panel and item rolls use this calculator. Select its
// equipment bonus and 2.1 humanity cap paths. Both alternative destinations
// already exist in the function, with the same register and stack layout.
constexpr std::array discoveryJumps{
    Jump{0x2E293A, {0x74, 0x16}, {0xEB, 0x0E}},
    Jump{0x2E295D, {0x77, 0x76}, {0xEB, 0x6E}},
};
constexpr auto rangeLength = discoveryJumps.back().rva + 2 - discoveryJumps.front().rva;
constexpr Address bonusRva = 0x1A2B18C;
constexpr auto originalBonus = std::bit_cast<std::uint32_t>(2.0f);
constexpr auto maximumBonus = std::bit_cast<std::uint32_t>(999'999.0f / 100.0f - 2.1f);

class DiscoveryWriteScope {
public:
    DiscoveryWriteScope(HANDLE writer, Address address)
        : writer_(writer), start_(reinterpret_cast<void*>(address)) {
        if (!VirtualProtectEx(writer_, start_, rangeLength, PAGE_EXECUTE_READWRITE, &protection_))
            throw std::runtime_error("无法修改当前游戏的寻宝计算。");
    }
    ~DiscoveryWriteScope() {
        if (!finished_) {
            FlushInstructionCache(writer_, start_, rangeLength);
            DWORD ignored{};
            VirtualProtectEx(writer_, start_, rangeLength, protection_, &ignored);
        }
    }
    void Finish() {
        bool flushed = FlushInstructionCache(writer_, start_, rangeLength) != FALSE;
        DWORD ignored{};
        bool restored = VirtualProtectEx(writer_, start_, rangeLength, protection_, &ignored) != FALSE;
        finished_ = flushed && restored;
        if (!finished_) throw std::runtime_error("无法确认寻宝计算修改已完整生效。");
    }
private:
    HANDLE writer_;
    void* start_;
    DWORD protection_{};
    bool finished_{};
};

}

void FeatureState::Operation::ApplyMaxItemDiscovery(bool enabled) {
    if (enabled) {
        try {
            ApplyItemDiscoveryRatio(true);
            ApplyLootAwardAll(true);
        } catch (...) {
            const auto failure = std::current_exception();
            try { ApplyMaxItemDiscovery(false); }
            catch (...) { /* Keep outstanding ownership for the next disable. */ }
            std::rethrow_exception(failure);
        }
        return;
    }

    std::exception_ptr failure;
    try { ApplyLootAwardAll(false); }
    catch (...) { failure = std::current_exception(); }
    try { ApplyItemDiscoveryRatio(false); }
    catch (...) { if (!failure) failure = std::current_exception(); }
    if (failure) std::rethrow_exception(failure);
}

void FeatureState::Operation::ApplyItemDiscoveryRatio(bool enabled) {
    if (!enabled && ledger.empty()) return;

    bool needsJumpWrite = false;
    for (const auto& jump : discoveryJumps) {
        const Address address = image + jump.rva;
        std::array<std::uint8_t, 2> bytes{};
        if (!memory.TryRead(address, bytes))
            throw std::runtime_error("暂时无法读取当前游戏的寻宝计算。");
        for (std::size_t slot = 0; slot < bytes.size(); ++slot) {
            const auto current = bytes[slot];
            if (current != jump.original[slot]
                && (current != jump.maximum[slot] || !ledger.contains(address + slot)))
                throw std::runtime_error("当前寻宝计算与已验证的游戏版本不一致。");
            needsJumpWrite |= current != (enabled ? jump.maximum[slot] : jump.original[slot]);
        }
    }
    const Address bonus = image + bonusRva;
    int rawBonus{};
    if (!memory.TryReadInt32(bonus, rawBonus))
        throw std::runtime_error("暂时无法读取当前游戏的寻宝加成。");
    const auto currentBonus = std::bit_cast<std::uint32_t>(rawBonus);
    if (currentBonus != originalBonus && (currentBonus != maximumBonus || !ledger.contains(bonus)))
        throw std::runtime_error("当前寻宝加成与已验证的游戏版本不一致。");
    if (enabled && !needsJumpWrite && currentBonus == maximumBonus) return;

    {
        // Restore the bonus before returning the calculator to its normal
        // paths, so the raised bonus never survives a completed disable.
        if (!enabled) Override(bonus, originalBonus, 0xFFFFFFFF, false);
        if (needsJumpWrite) {
            DiscoveryWriteScope page(writer, image + discoveryJumps.front().rva);
            for (const auto& jump : discoveryJumps) {
                const Address address = image + jump.rva;
                // Both displacements lead to valid targets throughout the
                // single-byte transitions, even while the game runs.
                if (enabled) {
                    Override(address + 1, jump.maximum[1], 0xFF, true, true);
                    Override(address, jump.maximum[0], 0xFF, true, true);
                } else {
                    Override(address, 0, 0xFF, false, true);
                    Override(address + 1, 0, 0xFF, false, true);
                }
            }
            page.Finish();
        }
        if (enabled && currentBonus != maximumBonus) {
            Override(bonus, maximumBonus, 0xFFFFFFFF, true);
        }
        for (const auto& jump : discoveryJumps) {
            std::array<std::uint8_t, 2> readback{};
            if (!memory.TryRead(image + jump.rva, readback) || readback != (enabled ? jump.maximum : jump.original))
                throw std::runtime_error("无法确认寻宝计算已完整更新。");
        }
        int bonusReadback{};
        if (!memory.TryReadInt32(bonus, bonusReadback)
            || std::bit_cast<std::uint32_t>(bonusReadback) != (enabled ? maximumBonus : originalBonus))
            throw std::runtime_error("无法确认寻宝加成已完整更新。");
        if (!enabled) ledger.clear();
    }
}

}
