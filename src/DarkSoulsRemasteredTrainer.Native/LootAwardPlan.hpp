#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace dsr {

inline constexpr std::int32_t LootSidecarSeparator = -1;
inline constexpr std::uint32_t LootNegativeFlagMask = 0xFFF8'0000;
inline constexpr std::uint32_t LootNegativeFlagTag = 0xE080'0000;

struct LootLookupEntry {
    std::int32_t sourceId;
    std::uint32_t firstRow;
};

struct LootSidecarRow {
    std::int32_t sourceId;
    std::array<std::uint8_t, 0x94> data;
};

static_assert(sizeof(LootLookupEntry) == 8);
static_assert(offsetof(LootSidecarRow, data) == 4);
static_assert(sizeof(LootSidecarRow) == 0x98);

struct LootAwardPlan {
    std::vector<LootLookupEntry> entries;
    std::vector<LootSidecarRow> rows;
};

LootAwardPlan BuildLootAwardPlan(std::span<const std::uint8_t> originalTable);

} // namespace dsr
