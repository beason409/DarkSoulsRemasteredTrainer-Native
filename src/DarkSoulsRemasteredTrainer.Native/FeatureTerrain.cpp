#include "FeatureState.hpp"

#include <algorithm>
#include <exception>
#include <limits>
#include <stdexcept>

namespace dsr {
namespace {

using feature_detail::ReadAt;

constexpr Address SoloParamManager = 0x1C7E000;
constexpr int SpEffectParam = 0x450;
constexpr int ParamDataOffset = 0x38;
constexpr int HeaderSize = 0x30;
constexpr int RowCount = 850;
constexpr int DescriptorSize = 12;
constexpr int RowSize = 0x170;
constexpr int FirstRow = HeaderSize + RowCount * DescriptorSize;
constexpr int EndRows = FirstRow + RowCount * RowSize;
constexpr std::string_view ParamType = "SP_EFFECT_PARAM_ST";
constexpr int CategoryOffset = 0x13E;
constexpr int PriorityOffset = 0x140;
constexpr int StateInfoOffset = 0x156;
constexpr int MoveTypeOffset = 0x158;
constexpr int PoisonPowerOffset = 0xCC;
constexpr int ReplacementEffectOffset = 0x124;
constexpr int WaterMoveType = 4;
constexpr std::uint32_t FullByte = 0xFF;
constexpr std::uint32_t FullWord = std::numeric_limits<std::uint32_t>::max();
constexpr int NoReplacementEffect = -1;

struct EffectRow {
    int id;
    int index;

    constexpr int DescriptorOffset() const { return HeaderSize + index * DescriptorSize; }
    constexpr Address AddressAt(Address table, int offset) const { return table + FirstRow + index * RowSize + offset; }
};

struct GroundMovement {
    EffectRow row;
    int priority;
};

constexpr std::array GroundMovementEffects{
    GroundMovement{{4002, 378}, 5},
    GroundMovement{{4003, 379}, 6},
    GroundMovement{{4100, 394}, 4},
};

// The poison swamp material attaches a short effect that adds the poison
// effect when it expires. Cancel that transition; let native poison rules run.
constexpr EffectRow PoisonSwampContact{4020, 390};
constexpr EffectRow PoisonSwampPoison{4021, 391};

Address ReadTerrainTable(const ProcessMemory& memory, Address image) {
    const Address manager = memory.ReadPointer(image + SoloParamManager);
    const Address descriptor = memory.ReadPointer(manager + SpEffectParam);
    return memory.ReadPointer(descriptor + ParamDataOffset);
}

bool HasEffectRow(const ProcessMemory& memory, Address table, EffectRow row) {
    std::array<std::uint8_t, DescriptorSize> descriptor{};
    return memory.TryRead(table + row.DescriptorOffset(), descriptor)
        && ReadAt<int>(descriptor, 0) == row.id
        && row.AddressAt(table, 0) == table + ReadAt<int>(descriptor, 4);
}

bool HasRetailTerrainLayout(const ProcessMemory& memory, Address table) {
    std::array<std::uint8_t, HeaderSize> header{};
    if (!memory.TryRead(table, header) || ReadAt<std::uint16_t>(header, 0xA) != RowCount || header[0x2C] != 0
        || !std::equal(ParamType.begin(), ParamType.end(), header.begin() + 0xC)
        || header[0xC + ParamType.size()] != 0)
        return false;
    const int names = ReadAt<int>(header, 0);
    if (names < EndRows || names - EndRows > 16)
        return false;

    return HasEffectRow(memory, table, PoisonSwampContact) && HasEffectRow(memory, table, PoisonSwampPoison)
        && std::all_of(GroundMovementEffects.begin(), GroundMovementEffects.end(),
            [&](const GroundMovement& effect) { return HasEffectRow(memory, table, effect.row); });
}

} // namespace

void FeatureState::Operation::ApplyTerrainImmunity(bool enabled) {
    std::exception_ptr failure;
    if (enabled) {
        const bool alreadyProtected = state.lavaProtection.installed;
        try {
            ApplyTerrainParameters(true);
            ApplyLavaRejection(true);
            return;
        } catch (...) {
            if (alreadyProtected) throw;
            failure = std::current_exception();
        }
    }

    try { ApplyLavaRejection(false); }
    catch (...) { if (!failure) failure = std::current_exception(); }
    try { ApplyTerrainParameters(false); }
    catch (...) { if (!failure) failure = std::current_exception(); }
    if (failure) std::rethrow_exception(failure);
}

void FeatureState::Operation::ApplyTerrainParameters(bool enabled) {
    if (!enabled && state.terrainTable == 0)
        return;

    const Address table = ReadTerrainTable(memory, image);
    if (table == 0)
        throw std::runtime_error("暂时无法读取游戏的地形参数。请载入角色后再试。");

    if (state.terrainTable != 0 && state.terrainTable != table) {
        // The old table may have been freed during a parameter reload.
        for (const auto& effect : GroundMovementEffects)
            ledger.erase(effect.row.AddressAt(state.terrainTable, MoveTypeOffset));
        ledger.erase(PoisonSwampContact.AddressAt(state.terrainTable, ReplacementEffectOffset));
        state.terrainTable = 0;
    }
    if (!enabled && state.terrainTable == 0)
        return;

    if (!HasRetailTerrainLayout(memory, table))
        throw std::runtime_error("地形参数不符合已验证的游戏版本。");

    const Address poisonLink = PoisonSwampContact.AddressAt(table, ReplacementEffectOffset);
    if (enabled) {
        for (const auto& effect : GroundMovementEffects) {
            std::array<std::uint8_t, MoveTypeOffset - CategoryOffset + 1> fields{};
            const auto moveAddress = effect.row.AddressAt(table, MoveTypeOffset);
            if (!memory.TryRead(effect.row.AddressAt(table, CategoryOffset), fields)
                || ReadAt<std::uint16_t>(fields, 0) != 1000 || fields[PriorityOffset - CategoryOffset] != effect.priority
                || fields[StateInfoOffset - CategoryOffset] != 0
                || (fields.back() != WaterMoveType && (fields.back() != 0 || !ledger.contains(moveAddress))))
                throw std::runtime_error("地形减速参数已变化，请重新载入原版游戏参数后再试。");
        }

        int replacement = 0;
        int poisonPower = 0;
        if (!memory.TryReadInt32(poisonLink, replacement)
            || (replacement != PoisonSwampPoison.id
                && (replacement != NoReplacementEffect || !ledger.contains(poisonLink)))
            || memory.ReadByte(PoisonSwampContact.AddressAt(table, StateInfoOffset)) != 0
            || !memory.TryReadInt32(PoisonSwampPoison.AddressAt(table, PoisonPowerOffset), poisonPower) || poisonPower != 3
            || memory.ReadByte(PoisonSwampPoison.AddressAt(table, StateInfoOffset)) != 2)
            throw std::runtime_error("毒池参数已变化，请重新载入原版游戏参数后再试。");
    }

    if (ReadTerrainTable(memory, image) != table)
        throw std::runtime_error("地形参数表正在切换，请稍后重试。");

    state.terrainTable = table;
    for (const auto& effect : GroundMovementEffects)
        Override(effect.row.AddressAt(table, MoveTypeOffset), 0, FullByte, enabled, true);
    Override(poisonLink, static_cast<std::uint32_t>(NoReplacementEffect), FullWord, enabled);
    if (!enabled)
        state.terrainTable = 0;
}

} // namespace dsr
