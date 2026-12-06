#pragma once

#include "TrainerCore.hpp"

#include <bit>
#include <cstring>
#include <map>
#include <string_view>
#include <vector>

namespace dsr {

namespace feature_detail {
template <typename T>
T ReadAt(std::span<const std::uint8_t> data, std::size_t offset) {
    static_assert(std::endian::native == std::endian::little);
    T value{};
    std::memcpy(&value, data.data() + offset, sizeof(value));
    return value;
}
}  // namespace feature_detail

struct FeatureState {
    struct ActiveFeature {
        PlayerState owner;
        int value;
        bool pendingRestore = false;
        bool requested = true;
        bool restoreAfterOfflineLoss = false;
    };

    struct MemoryOverride {
        std::uint32_t original;
        std::uint32_t lastWritten;
        std::uint32_t mask;
        bool isByte;
    };

    using Ledger = std::map<Address, MemoryOverride>;
    static constexpr std::array<std::uint8_t, 3> statusImmunityMasks{0x0C, 0x10, 0x20};

    struct WeightBank {
        int offset;
        std::string_view type;
        int rowCount;
        int rowSize;
        int weightOffset;
    };

    struct WeightOverride {
        WeightBank bank;
        Address table;
        std::vector<Address> cells;
    };

    struct LootAwardOverride {
        Address table{};
        Address code{};
        Address control{};
        std::size_t codeSize{};
        bool applied{};
        bool unwindRegistered{};
        bool registeringUnwind{};
        UniqueHandle unwindThread{};
    };

    struct EquippedDurability {
        int slotIndex;
        int itemKind;
        int itemId;
        int durability;
    };

    struct PlayerAnimation {
        Address player;
        Address controller;
        Address animation;

        bool operator==(const PlayerAnimation&) const = default;
    };

    struct MovementGuard {
        Address code{};
        Address control{};
        std::size_t codeSize{};
        Address animation{};
        std::uint32_t originalRate{};
        bool installed{};
    };

    struct HitProtection {
        Address code{};
        std::size_t size{};
        bool installed{};
    };

    struct GamePacerClock {
        Address cell{};
        std::uint64_t stockFrequency{};
        std::uint64_t frequency{};
        int tenths{10};
    };

    struct Operation {
        FeatureState& state;
        GameSession& session;
        const ProcessMemory& memory;
        Address image;
        HANDLE writer;
        TrainerFeature feature;
        Ledger& ledger;

        Operation(FeatureState&, GameSession&, HANDLE, TrainerFeature);
        void Run(const PlayerState& player, int value, bool enabled);
        bool RestoreDetached(Address movementPlayer = 0, bool holdActor = false);
        bool RestoreOwnedActor(const PlayerState&);
        void Override(Address, std::uint32_t value, std::uint32_t mask, bool enabled, bool isByte = false);
        void Override(Ledger&, Address, std::uint32_t value, std::uint32_t mask, bool enabled, bool isByte = false);

        bool OwnsResonanceEffect() const;
        void ApplyResonanceEffect(Address player, int value, bool enabled);
        void ApplyHitRejection(bool enabled);
        void ApplyLavaRejection(bool enabled);
        void ApplyInventoryUseProtection(bool enabled);
        void ApplyGameSpeed(int value, bool enabled);
        void ApplyTerrainImmunity(bool enabled);
        void ApplyTerrainParameters(bool enabled);
        void ApplyMaxItemDiscovery(bool enabled);
        void ApplyItemDiscoveryRatio(bool enabled);
        void ApplyLootAwardAll(bool enabled);
        void ApplyZeroWeight(bool enabled);
        void MaintainEquipmentDurability(const PlayerState&, bool enabled);
        void RestoreWeightOverrides();
        bool IsCurrentWeightTable(Address manager, const WeightOverride&) const;

        void ApplyMovement(const PlayerState&, int value, bool enabled);
        bool RestoreMovementOverrides(Address player, bool retryUnverified = false);
        std::optional<PlayerAnimation> ReadPlayerAnimation(Address player) const;
        void ApplyAnimationRate(const PlayerAnimation&, float multiplier);
        void SetMovementGuard(Address animation, std::uint32_t originalRate = 0);
    };

    void Forget(TrainerFeature feature);

    std::map<TrainerFeature, ActiveFeature> active;
    std::map<TrainerFeature, int> suspended;
    std::map<TrainerFeature, Ledger> overrides;
    Ledger resonanceDuration;
    std::array<Ledger, statusImmunityMasks.size()> resonanceImmunity;
    std::uint8_t resonanceUsers = 0;
    bool resonanceReady = false;
    bool damageMultiplierReady = false;
    bool inventoryUseProtected = false;
    GamePacerClock gamePacerClock;
    LootAwardOverride lootAward;
    Address terrainTable = 0;
    std::vector<WeightOverride> weightOverrides;
    bool weightsApplied = false;
    std::map<Address, EquippedDurability> equippedDurability;
    Address durabilityOwner = 0;
    std::optional<PlayerAnimation> playerAnimation;
    MovementGuard movementGuard;
    HitProtection hitProtection;
    HitProtection lavaProtection;
};

}  // namespace dsr
