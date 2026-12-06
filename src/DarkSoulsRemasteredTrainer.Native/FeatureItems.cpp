#include "FeatureState.hpp"
#include "FeatureCodePatch.hpp"

namespace dsr {
namespace {

constexpr Address InventoryUseCheck = 0x74A298;
constexpr Address InventoryUseBranch = 0x74A29B;
constexpr std::array<std::uint8_t, 5> StockInventoryUseCheck{0x45, 0x84, 0xC0, 0x75, 0x29};
constexpr std::array<std::uint8_t, 2> StockBranch{0x75, 0x29};
constexpr std::array<std::uint8_t, 2> SkipInventoryDebit{0xEB, 0x29};

}  // namespace

void FeatureState::Operation::ApplyInventoryUseProtection(bool enabled) {
    if (enabled == state.inventoryUseProtected) return;

    const Address site = image + InventoryUseBranch;
    const std::array ranges{feature_detail::CodeRange{image + InventoryUseCheck, StockInventoryUseCheck.size()}};
    for (int attempt = 0; attempt < 25; ++attempt) {
        if (const auto paused = feature_detail::PauseThreadsOutside(memory.ProcessId(), ranges)) {
            if (enabled) {
                std::array<std::uint8_t, StockInventoryUseCheck.size()> actual{};
                if (!memory.TryRead(image + InventoryUseCheck, actual) || actual != StockInventoryUseCheck)
                    throw std::runtime_error("背包使用判定与已验证的版本不符。");
                if (!feature_detail::OfflineFlagsMatch(memory, image))
                    throw std::runtime_error("离线会话已变化，请重新启用该功能。");
            }

            // The native branch is reached only for a queued inventory use. It
            // skips the debit and still clears the request and updates the menu.
            state.inventoryUseProtected = true;
            try {
                feature_detail::UpdateCodeSite(memory, writer, site, StockBranch, SkipInventoryDebit, enabled);
            } catch (...) {
                std::array<std::uint8_t, StockBranch.size()> actual{};
                if (memory.TryRead(site, actual) && actual == StockBranch)
                    state.inventoryUseProtected = false;
                throw;
            }
            state.inventoryUseProtected = enabled;
            return;
        }
        Sleep(1);
    }
    throw std::runtime_error("游戏正在处理背包物品，请稍后重试。");
}

}  // namespace dsr
