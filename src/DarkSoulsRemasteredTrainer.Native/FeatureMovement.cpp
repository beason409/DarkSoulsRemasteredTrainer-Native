#include "FeatureState.hpp"
#include "FeatureCodePatch.hpp"

#include <cmath>
#include <stdexcept>

namespace dsr {
namespace {

constexpr int CharacterController = 0x68;
constexpr int ControllerOwner = 0x10;
constexpr int ControllerAnimation = 0x18;
constexpr Address PlayerControllerVtable = 0x132C258;
constexpr int NativeAnimationRate = 0x78;
constexpr int AnimationRateOverride = 0xA8;
constexpr std::uint32_t FullValue = 0xFFFF'FFFF;
constexpr Address RateSelection = 0x435AE8;
constexpr std::array<std::uint8_t, 16> StockRateSelection{
    0x7A, 0x07, 0x75, 0x05, 0xF3, 0x0F, 0x10, 0x41, 0x78, 0xF3, 0x0F, 0x59, 0xF0, 0x45, 0x32, 0xFF,
};

extern "C" {
extern const std::uint8_t DsrMovementRateStart[], DsrMovementRateAddresses[], DsrMovementRateEnd[];
}

struct RateControl {
    Address animation{};
    std::uint32_t originalRate{};
};
static_assert(offsetof(RateControl, originalRate) == sizeof(Address));

std::span<const std::uint8_t> Bytes(const auto& value) {
    return {reinterpret_cast<const std::uint8_t*>(&value), sizeof(value)};
}

void UpdateRateSelection(const ProcessMemory& memory, HANDLE writer, Address address,
    const FeatureState::MovementGuard& guard, bool install) {
    using namespace feature_detail;
    // The leaf call returns to a short jump that skips the absolute target.
    std::array<std::uint8_t, 16> branch{0xFF, 0x15, 0x02, 0, 0, 0, 0xEB, 0x08};
    std::memcpy(branch.data() + 8, &guard.code, sizeof(guard.code));
    const std::array protectedRanges{CodeRange{address, branch.size()}, CodeRange{guard.code, guard.codeSize}};
    for (int attempt = 0; attempt < 25; ++attempt) {
        if (const auto paused = PauseThreadsOutside(memory.ProcessId(), protectedRanges)) {
            if (install && !OfflineFlagsMatch(memory, address - RateSelection))
                throw std::runtime_error("离线会话已变化，请重新启用角色动作速度。");
            UpdateCodeSite(memory, writer, address, StockRateSelection, branch, install);
            return;
        }
        Sleep(1);
    }
    throw std::runtime_error("游戏正在更新角色动作，请稍后重试。");
}

}  // namespace

void FeatureState::Operation::ApplyMovement(const PlayerState& player, int value, bool enabled) {
    if (!enabled || value == 10) {
        if (!RestoreMovementOverrides(player.player, true))
            throw std::runtime_error("角色动画暂不可用，动作速度正在等待恢复。");
        return;
    }

    const auto animation = ReadPlayerAnimation(player.player);
    if (!animation)
        return;
    if (state.playerAnimation != animation) {
        // A replacement controller or animation object can reuse the old memory.
        ledger.clear();
        state.playerAnimation = animation;
    }
    ApplyAnimationRate(*animation, static_cast<float>(value) / 10.0f);
}

std::optional<FeatureState::PlayerAnimation> FeatureState::Operation::ReadPlayerAnimation(Address player) const {
    if (!player)
        return std::nullopt;
    const Address controller = memory.ReadPointer(player + CharacterController);
    if (!controller || memory.ReadPointer(controller) != image + PlayerControllerVtable
        || memory.ReadPointer(controller + ControllerOwner) != player)
        return std::nullopt;
    const Address animation = memory.ReadPointer(controller + ControllerAnimation);
    if (!animation)
        return std::nullopt;
    return PlayerAnimation{player, controller, animation};
}

void FeatureState::Operation::ApplyAnimationRate(const PlayerAnimation& target, float multiplier) {
    const Address address = target.animation + AnimationRateOverride;
    int current = 0;
    float normal = 0.0f;
    if (!memory.TryReadInt32(address, current) || !memory.TryReadSingle(target.animation + NativeAnimationRate, normal)
        || ReadPlayerAnimation(target.player) != target)
        return;

    std::uint32_t original = std::bit_cast<std::uint32_t>(current);
    if (const auto prior = ledger.find(address); prior != ledger.end()) {
        if (prior->second.lastWritten == original)
            original = prior->second.original;
        else
            ledger.erase(prior);
    }

    const float originalRate = std::bit_cast<float>(original);
    // The engine uses 1.0 in the override field to select the native rate.
    const float baseline = originalRate == 1.0f ? normal : originalRate;
    if (!std::isfinite(baseline) || baseline <= 0.0f || baseline > 4.0f) {
        Override(address, 0, FullValue, false);
        SetMovementGuard(0);
        return;
    }

    float scaled = baseline * multiplier;
    if (scaled == 1.0f)
        scaled = std::nextafter(1.0f, 2.0f);
    SetMovementGuard(target.animation, original);
    Override(address, std::bit_cast<std::uint32_t>(scaled), FullValue, true);
}

void FeatureState::Operation::SetMovementGuard(Address animation, std::uint32_t originalRate) {
    auto& guard = state.movementGuard;
    const Address site = image + RateSelection;
    if (!animation) {
        if (!guard.code) return;
        ProcessMemory::Write(writer, guard.control, Bytes(Address{}));
        guard.animation = 0;
        UpdateRateSelection(memory, writer, site, guard, false);
        VirtualFreeEx(writer, reinterpret_cast<void*>(guard.code), 0, MEM_RELEASE);
        VirtualFreeEx(writer, reinterpret_cast<void*>(guard.control), 0, MEM_RELEASE);
        guard = {};
        return;
    }

    if (!guard.code) {
        auto actual = StockRateSelection;
        if (!memory.TryRead(site, actual) || actual != StockRateSelection)
            throw std::runtime_error("游戏动作计时指令与已验证的版本不符。");

        const auto start = reinterpret_cast<Address>(DsrMovementRateStart);
        const auto size = reinterpret_cast<Address>(DsrMovementRateEnd) - start;
        const auto addressesOffset = reinterpret_cast<Address>(DsrMovementRateAddresses) - start;
        using StubAddresses = std::array<Address, 2>;
        if (size > 4096 || addressesOffset + sizeof(StubAddresses) != size)
            throw std::runtime_error("无法验证离梯计时程序的布局。");
        std::vector<std::uint8_t> code(DsrMovementRateStart, DsrMovementRateStart + size);
        void* dataPage = VirtualAllocEx(writer, nullptr, sizeof(RateControl), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        void* codePage = VirtualAllocEx(writer, nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        try {
            if (!dataPage || !codePage) throw std::runtime_error("无法分配角色动作计时缓冲区。");
            const Address control = reinterpret_cast<Address>(dataPage);
            const StubAddresses addresses{control, image + Build::WorldManager};
            std::memcpy(code.data() + addressesOffset, addresses.data(), sizeof(addresses));
            ProcessMemory::Write(writer, reinterpret_cast<Address>(codePage), code);
            DWORD oldProtection{};
            if (!VirtualProtectEx(writer, codePage, size, PAGE_EXECUTE_READ, &oldProtection)
                || !FlushInstructionCache(writer, codePage, size))
                throw std::runtime_error("暂时无法同步离梯计时程序。");
            guard = {reinterpret_cast<Address>(codePage), control, size};
        } catch (...) {
            if (codePage) VirtualFreeEx(writer, codePage, 0, MEM_RELEASE);
            if (dataPage) VirtualFreeEx(writer, dataPage, 0, MEM_RELEASE);
            throw;
        }
    }

    if (guard.animation != animation) {
        ProcessMemory::Write(writer, guard.control, Bytes(Address{}));
        guard.animation = 0;
    }
    if (guard.originalRate != originalRate) {
        ProcessMemory::Write(writer, guard.control + offsetof(RateControl, originalRate), Bytes(originalRate));
        guard.originalRate = originalRate;
    }
    if (guard.animation != animation) {
        ProcessMemory::Write(writer, guard.control, Bytes(animation));
        guard.animation = animation;
    }
    if (!guard.installed) {
        UpdateRateSelection(memory, writer, site, guard, true);
        guard.installed = true;
    }
}

bool FeatureState::Operation::RestoreMovementOverrides(Address player, bool deferUnreadable) {
    if (!state.playerAnimation || ledger.empty()) {
        SetMovementGuard(0);
        state.playerAnimation.reset();
        return true;
    }

    const auto animation = ReadPlayerAnimation(player);
    if (deferUnreadable && !animation)
        return false;
    if (animation == state.playerAnimation)
        Override(animation->animation + AnimationRateOverride, 0, FullValue, false);

    SetMovementGuard(0);
    ledger.clear();
    state.playerAnimation.reset();
    return true;
}

}  // namespace dsr
