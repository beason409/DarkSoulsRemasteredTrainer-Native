#include "FeatureState.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <utility>

namespace dsr {
namespace {

using feature_detail::ReadAt;
constexpr Address SoloParamManager = 0x1C7E000;
constexpr int ParamHeaderSize = 0x30;
constexpr int ParamRowEntrySize = 12;
constexpr int ParamDataOffset = 0x38;
constexpr int SpecialEffectBank = 0x450;
constexpr int SpecialEffectRows = 850;
constexpr int SpecialEffectRowSize = 0x170;
constexpr int FirstResonanceRow = 37;
constexpr int FirstResonanceId = 40;
constexpr int ResonanceRows = 5;
constexpr int EffectDurationOffset = 0x8;
constexpr int FirstAttackDamageRate = 0x38;
constexpr int AttackDamageTypes = 4;
constexpr int ImmunityFlagOffset = 0x161;
constexpr std::uint8_t DamageResonanceUser = 0x01;
constexpr std::uint8_t PoisonImmunityMask = FeatureState::statusImmunityMasks[0];
constexpr std::uint8_t BleedImmunityMask = FeatureState::statusImmunityMasks[1];
constexpr std::uint8_t CurseImmunityMask = FeatureState::statusImmunityMasks[2];
constexpr std::uint8_t AllImmunityFlags = PoisonImmunityMask | BleedImmunityMask | CurseImmunityMask;
constexpr std::uint8_t StatusImmunityUser = 0x40;
constexpr float StockDefaultResonanceDuration = 1.0f;
constexpr float FullResonanceDuration = 4.0f;
constexpr std::string_view SpecialEffectType = "SP_EFFECT_PARAM_ST";
constexpr std::uint32_t FullValue = 0xFFFF'FFFF;

std::uint8_t ResonanceUser(TrainerFeature feature) {
    switch (feature) {
        case TrainerFeature::PlayerDamageMultiplier: return DamageResonanceUser;
        case TrainerFeature::PoisonImmunity: return PoisonImmunityMask;
        case TrainerFeature::BleedImmunity: return BleedImmunityMask;
        case TrainerFeature::CurseImmunity: return CurseImmunityMask;
        case TrainerFeature::StatusImmunity: return StatusImmunityUser;
        default: return 0;
    }
}

bool HasRetailResonanceRows(const ProcessMemory& memory, Address table) {
    constexpr int firstRecord = ParamHeaderSize + SpecialEffectRows * ParamRowEntrySize;
    constexpr int endRecord = firstRecord + SpecialEffectRows * SpecialEffectRowSize;
    std::array<std::uint8_t, ParamHeaderSize + (FirstResonanceRow + ResonanceRows) * ParamRowEntrySize> prefix{};
    if (!memory.TryRead(table, prefix) || prefix[0x2C] != 0 || ReadAt<std::uint16_t>(prefix, 0xA) != SpecialEffectRows
        || !std::equal(SpecialEffectType.begin(), SpecialEffectType.end(), prefix.begin() + 0xC)
        || prefix[0xC + SpecialEffectType.size()] != 0)
        return false;
    const int names = ReadAt<int>(prefix, 0);
    if (names < endRecord || names - endRecord > 16)
        return false;

    for (int index = 0; index < ResonanceRows; ++index) {
        const int row = FirstResonanceRow + index;
        const int entry = ParamHeaderSize + row * ParamRowEntrySize;
        if (ReadAt<int>(prefix, entry) != FirstResonanceId + index
            || ReadAt<int>(prefix, entry + 4) != firstRecord + row * SpecialEffectRowSize)
            return false;
    }
    return true;
}

Address FindActiveResonance(const ProcessMemory& memory, Address player, std::span<const Address> rows, bool renewed) {
    constexpr int effectList = 0x278;
    constexpr int listHead = 0x8;
    constexpr int remainingDuration = 0;
    constexpr int initialDuration = 4;
    constexpr int nodeFlags = 0x14;
    constexpr int nodeRow = 0x38;
    constexpr int nextNode = 0x40;
    constexpr std::uint32_t inactiveFlags = 0x800C'0003;
    const Address list = memory.ReadPointer(player + effectList);
    Address node = memory.ReadPointer(list + listHead);
    for (int count = 0; node && count < 256; ++count) {
        std::array<std::uint8_t, nextNode + sizeof(Address)> entry{};
        if (!memory.TryRead(node, entry))
            return 0;
        const Address row = ReadAt<Address>(entry, nodeRow);
        if ((ReadAt<std::uint32_t>(entry, nodeFlags) & inactiveFlags) == 0
            && ReadAt<float>(entry, remainingDuration) > 0.0f
            && (!renewed || ReadAt<float>(entry, initialDuration) == FullResonanceDuration)
            && std::ranges::find(rows, row) != rows.end())
            return row;
        node = ReadAt<Address>(entry, nextNode);
    }
    return 0;
}

constexpr std::array<FeatureState::WeightBank, 3> WeightBanks{{
    {0x18, "EQUIP_PARAM_WEAPON_ST", 1245, 0x110, 0x0C},
    {0x60, "EQUIP_PARAM_PROTECTOR_ST", 324, 0xE8, 0x20},
    {0xA8, "EQUIP_PARAM_ACCESSORY_ST", 41, 0x40, 0x08},
}};

struct ParamImage {
    Address table;
    std::vector<std::uint8_t> data;
};

std::optional<ParamImage> ReadParam(const ProcessMemory& memory, Address descriptor, std::string_view type,
    int rowCount, int rowSize) {
    const Address table = memory.ReadPointer(descriptor + ParamDataOffset);
    std::array<std::uint8_t, ParamHeaderSize> header{};
    if (!memory.TryRead(table, header) || header[0x2C] != 0 || ReadAt<std::uint16_t>(header, 0xA) != rowCount
        || !std::equal(type.begin(), type.end(), header.begin() + 0xC) || header[0xC + type.size()] != 0)
        return std::nullopt;

    const int firstRecord = ParamHeaderSize + rowCount * ParamRowEntrySize;
    const int endRecord = firstRecord + rowCount * rowSize;
    const int nameTable = ReadAt<int>(header, 0);
    if (nameTable < endRecord || nameTable - endRecord > 16)
        return std::nullopt;

    std::vector<std::uint8_t> data(static_cast<std::size_t>(endRecord));
    if (!memory.TryRead(table, data) || !std::equal(header.begin(), header.end(), data.begin()))
        return std::nullopt;

    for (int row = 0; row < rowCount; ++row) {
        const int entry = ParamHeaderSize + row * ParamRowEntrySize;
        if (ReadAt<int>(data, entry + 4) != firstRecord + row * rowSize)
            return std::nullopt;
    }
    if (memory.ReadPointer(descriptor + ParamDataOffset) != table)
        return std::nullopt;
    return ParamImage{table, std::move(data)};
}

}  // namespace

bool GameSession::IsFeaturePending(TrainerFeature feature) const {
    if (!features_ || !IsFeatureActive(feature))
        return false;
    if (feature == TrainerFeature::PlayerDamageMultiplier)
        return (features_->resonanceUsers & DamageResonanceUser) != 0 && !features_->damageMultiplierReady;
    const auto user = feature == TrainerFeature::NoHit ? StatusImmunityUser : ResonanceUser(feature);
    return (features_->resonanceUsers & user) != 0 && !features_->resonanceReady;
}

bool FeatureState::Operation::OwnsResonanceEffect() const {
    return (state.resonanceUsers & ResonanceUser(feature)) != 0;
}

void FeatureState::Operation::ApplyResonanceEffect(Address player, int value, bool enabled) {
    const bool damage = feature == TrainerFeature::PlayerDamageMultiplier;
    enabled = enabled && (!damage || value != 10);
    if (!enabled && !OwnsResonanceEffect() && ledger.empty())
        return;
    auto& ready = damage ? state.damageMultiplierReady : state.resonanceReady;
    if (enabled)
        ready = false;

    const Address manager = memory.ReadPointer(image + SoloParamManager);
    const Address descriptor = memory.ReadPointer(manager + SpecialEffectBank);
    const Address table = memory.ReadPointer(descriptor + ParamDataOffset);
    if (!HasRetailResonanceRows(memory, table))
        throw std::runtime_error("原版角色效果参数尚未加载或与当前游戏版本不符。");

    constexpr int firstRecord = ParamHeaderSize + SpecialEffectRows * ParamRowEntrySize;
    std::array<Address, ResonanceRows> rows{};
    std::array<Address, ResonanceRows * AttackDamageTypes> cells{};
    const int fieldsPerRow = damage ? AttackDamageTypes : 1;
    const auto addresses = std::span{cells}.first(ResonanceRows * fieldsPerRow);
    for (int index = 0; index < ResonanceRows; ++index) {
        const int row = FirstResonanceRow + index;
        rows[index] = table + firstRecord + row * SpecialEffectRowSize;
        for (int field = 0; field < fieldsPerRow; ++field)
            addresses[index * fieldsPerRow + field] = rows[index]
                + (damage ? FirstAttackDamageRate + field * sizeof(float) : ImmunityFlagOffset);
    }

    if (enabled && damage) {
        constexpr auto stockRate = std::bit_cast<int>(1.0f);
        for (const auto row : rows) {
            const Address start = row + FirstAttackDamageRate;
            std::array<std::uint8_t, AttackDamageTypes * sizeof(int)> rates{};
            if (!memory.TryRead(start, rates))
                throw std::runtime_error("玩家原版伤害倍率与已验证参数不符。");
            for (std::size_t offset = 0; offset < rates.size(); offset += sizeof(int)) {
                const int current = ReadAt<int>(rates, offset);
                const auto prior = ledger.find(start + offset);
                if (current != stockRate
                    && (prior == ledger.end() || prior->second.lastWritten != std::bit_cast<std::uint32_t>(current)))
                    throw std::runtime_error("玩家原版伤害倍率与已验证参数不符。");
            }
        }
    }

    const Address durationAddress = rows.front() + EffectDurationOffset;
    constexpr auto stockDuration = std::bit_cast<int>(StockDefaultResonanceDuration);
    constexpr auto extendedDuration = std::bit_cast<int>(FullResonanceDuration);
    int duration = 0;
    if (enabled && (!memory.TryReadInt32(durationAddress, duration)
        || (duration != stockDuration && duration != extendedDuration)))
        throw std::runtime_error("角色常驻效果的持续时间与已验证版本不符。");

    if (memory.ReadPointer(image + SoloParamManager) != manager
        || memory.ReadPointer(manager + SpecialEffectBank) != descriptor
        || memory.ReadPointer(descriptor + ParamDataOffset) != table)
        throw std::runtime_error("原版效果参数正在切换，请稍后重试。");

    // A parameter reload replaces the old rows. Never restore through a stale pointer.
    std::erase_if(ledger, [addresses](const auto& entry) {
        return std::ranges::find(addresses, entry.first) == addresses.end();
    });
    std::erase_if(state.resonanceDuration, [durationAddress](const auto& entry) {
        return entry.first != durationAddress;
    });

    const auto user = ResonanceUser(feature);
    const auto nextUsers = static_cast<std::uint8_t>(enabled ? state.resonanceUsers | user : state.resonanceUsers & ~user);
    if (enabled) {
        state.resonanceUsers = nextUsers;
        // The default effect expires after one second, while its native slot refreshes every three.
        // Match the other variants' four-second duration and wait for the game to cache it.
        Override(state.resonanceDuration, durationAddress, extendedDuration, FullValue, true);
    }
    if (damage) {
        const Address selected = enabled ? FindActiveResonance(memory, player, rows, false) : 0;
        const Address rateStart = selected + FirstAttackDamageRate;
        const Address rateEnd = rateStart + AttackDamageTypes * sizeof(float);
        // The damage collector multiplies active effects. Restore the previous row before moving the rate.
        for (const auto address : addresses) {
            if (address < rateStart || address >= rateEnd)
                Override(address, 0, FullValue, false);
        }
        if (selected) {
            const auto bits = std::bit_cast<std::uint32_t>(static_cast<float>(value) / 10.0f);
            for (auto address = rateStart; address < rateEnd; address += sizeof(float))
                Override(address, bits, FullValue, true);
        }
        ready = selected != 0;
    } else {
        const auto flags = nextUsers & StatusImmunityUser ? AllImmunityFlags : nextUsers & AllImmunityFlags;
        // One ledger per disjoint mask lets the standalone and composite
        // switches share an original byte without restoring each other's bits.
        for (std::size_t index = 0; index < state.resonanceImmunity.size(); ++index) {
            const auto mask = FeatureState::statusImmunityMasks[index];
            auto& changes = state.resonanceImmunity[index];
            std::erase_if(changes, [addresses](const auto& entry) {
                return std::ranges::find(addresses, entry.first) == addresses.end();
            });
            for (const auto address : addresses)
                Override(changes, address, mask, mask, (flags & mask) != 0, true);
        }
        if (enabled)
            ready = FindActiveResonance(memory, player, rows, true) != 0;
        else if (!flags)
            ready = false;
    }

    if (!enabled) {
        if (!nextUsers) {
            Override(state.resonanceDuration, durationAddress, 0, FullValue, false);
            state.resonanceReady = false;
        }
        state.resonanceUsers = nextUsers;
    }
}

bool FeatureState::Operation::IsCurrentWeightTable(Address manager, const WeightOverride& entry) const {
    const Address descriptor = memory.ReadPointer(manager + entry.bank.offset);
    return memory.ReadPointer(descriptor + ParamDataOffset) == entry.table;
}

void FeatureState::Operation::RestoreWeightOverrides() {
    state.weightsApplied = false;
    if (state.weightOverrides.empty())
        return;

    const Address manager = memory.ReadPointer(image + SoloParamManager);
    std::exception_ptr firstError;
    for (auto entry = state.weightOverrides.begin(); entry != state.weightOverrides.end();) {
        try {
            const Address descriptor = memory.ReadPointer(manager + entry->bank.offset);
            const Address table = memory.ReadPointer(descriptor + ParamDataOffset);
            if (!table || memory.ReadPointer(image + SoloParamManager) != manager
                || memory.ReadPointer(manager + entry->bank.offset) != descriptor
                || memory.ReadPointer(descriptor + ParamDataOffset) != table)
                throw std::runtime_error("装备参数表暂不可用，请稍后重试关闭负重清零。");
            for (const auto cell : entry->cells) {
                if (table == entry->table)
                    Override(cell, 0, FullValue, false);
                else
                    ledger.erase(cell);
            }
            entry = state.weightOverrides.erase(entry);
        } catch (...) {
            if (!firstError) firstError = std::current_exception();
            ++entry;
        }
    }
    if (firstError) std::rethrow_exception(firstError);
}

void FeatureState::Operation::ApplyZeroWeight(bool enabled) {
    if (!enabled) {
        RestoreWeightOverrides();
        return;
    }

    const Address manager = memory.ReadPointer(image + SoloParamManager);
    if (state.weightsApplied && std::all_of(state.weightOverrides.begin(), state.weightOverrides.end(),
        [this, manager](const WeightOverride& entry) { return IsCurrentWeightTable(manager, entry); }))
        return;
    RestoreWeightOverrides();

    // Validate the shape and weights of all banks before writing any of them.
    std::vector<WeightOverride> banks;
    banks.reserve(WeightBanks.size());
    for (const auto& bank : WeightBanks) {
        const Address descriptor = memory.ReadPointer(manager + bank.offset);
        auto parameter = ReadParam(memory, descriptor, bank.type, bank.rowCount, bank.rowSize);
        if (!parameter)
            throw std::runtime_error("装备参数表尚未加载或与当前 Steam 版本不符。");

        WeightOverride changes{bank, parameter->table, {}};
        changes.cells.reserve(bank.rowCount);
        for (int row = 0; row < bank.rowCount; ++row) {
            const int rowOffset = ReadAt<int>(parameter->data, 0x34 + row * ParamRowEntrySize);
            const int offset = rowOffset + bank.weightOffset;
            const auto weight = ReadAt<float>(parameter->data, offset);
            if (!std::isfinite(weight) || weight < 0 || weight > 1000)
                throw std::runtime_error("检测到异常的装备重量，未应用负重清零。");
            if (weight > 0)
                changes.cells.push_back(parameter->table + offset);
        }
        banks.push_back(std::move(changes));
    }

    state.weightOverrides = std::move(banks);
    for (const auto& entry : state.weightOverrides) {
        if (!IsCurrentWeightTable(manager, entry))
            throw std::runtime_error("装备参数表已切换，请关闭该功能后重试。");
        for (const auto cell : entry.cells)
            Override(cell, 0, FullValue, true);
    }
    state.weightsApplied = true;
}

void FeatureState::Operation::MaintainEquipmentDurability(const PlayerState& player, bool enabled) {
    if (!enabled || state.durabilityOwner != player.playerData) {
        state.equippedDurability.clear();
        state.durabilityOwner = 0;
    }
    if (!enabled)
        return;
    state.durabilityOwner = player.playerData;

    constexpr int InventoryIndexMap = 0x2A4;
    constexpr int EquippedItemIds = 0x324;
    constexpr int Inventory = 0x3A0;
    constexpr int FirstListCount = 0x20;
    constexpr int FirstList = 0x30;
    constexpr int SecondList = 0x38;
    constexpr int LastIndex = 0x60;
    constexpr int ItemSize = 0x1C;
    constexpr int DurabilityField = 0x14;
    constexpr int SlotCount = 12;

    const Address inventory = player.playerData + Inventory;
    int split = 0, last = 0;
    if (!memory.TryReadInt32(inventory + FirstListCount, split) || split < 0 || split > 16384
        || !memory.TryReadInt32(inventory + LastIndex, last) || last < -1 || last >= 16384)
        throw std::runtime_error("装备清单尚未就绪。");

    const Address first = memory.ReadPointer(inventory + FirstList);
    const Address second = memory.ReadPointer(inventory + SecondList);
    std::array<std::uint8_t, SlotCount * sizeof(int)> equipmentIndices{}, equipmentIds{};
    if (!memory.TryRead(player.playerData + InventoryIndexMap, equipmentIndices)
        || !memory.TryRead(player.playerData + EquippedItemIds, equipmentIds))
        throw std::runtime_error("装备槽位尚未就绪。");

    std::array<Address, SlotCount> seen{};
    auto seenEnd = seen.begin();
    std::array<std::uint8_t, ItemSize> item{};
    for (int slot = 0; slot < SlotCount; ++slot) {
        if (slot >= 4 && slot <= 7) // Ammunition has no wear.
            continue;
        const auto slotOffset = slot * sizeof(int);
        const int index = ReadAt<int>(equipmentIndices, slotOffset);
        const int equippedId = ReadAt<int>(equipmentIds, slotOffset);
        if (index < 0 || index > last || equippedId < 0)
            continue;

        const int listField = index < split ? FirstList : SecondList;
        const Address list = index < split ? first : second;
        const Address entry = list + index * ItemSize;
        if (list == 0 || !memory.TryRead(entry, item))
            continue;

        const int kind = ReadAt<int>(item, 0);
        const int id = ReadAt<int>(item, 4);
        const int durability = ReadAt<int>(item, DurabilityField);
        if (id != equippedId || durability < 0 || durability > 9999 || std::find(seen.begin(), seenEnd, entry) != seenEnd)
            continue;
        *seenEnd++ = entry;

        const auto prior = state.equippedDurability.find(entry);
        if (prior == state.equippedDurability.end() || prior->second.slotIndex != index || prior->second.itemKind != kind
            || prior->second.itemId != id || prior->second.durability <= durability) {
            state.equippedDurability.insert_or_assign(entry, EquippedDurability{index, kind, id, durability});
            continue;
        }

        int live = 0;
        if (memory.ReadPointer(inventory + listField) == list
            && memory.TryReadInt32(player.playerData + InventoryIndexMap + slotOffset, live) && live == index
            && memory.TryReadInt32(player.playerData + EquippedItemIds + slotOffset, live) && live == equippedId
            && memory.TryReadInt32(entry, live) && live == kind
            && memory.TryReadInt32(entry + 4, live) && live == id
            && memory.TryReadInt32(entry + DurabilityField, live) && live == durability)
            ProcessMemory::WriteInt32(writer, entry + DurabilityField, prior->second.durability);
    }

    std::erase_if(state.equippedDurability, [&seen, seenEnd](const auto& entry) {
        return std::find(seen.begin(), seenEnd, entry.first) == seenEnd;
    });
}

}  // namespace dsr
