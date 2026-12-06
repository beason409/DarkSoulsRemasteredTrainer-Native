#include "LootAwardPlan.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string_view>

namespace dsr {
namespace {

constexpr std::size_t HeaderSize = 0x30;
constexpr std::size_t DescriptorSize = 12;
constexpr std::size_t RowSize = 0x94;
constexpr std::string_view ParamType = "ITEMLOT_PARAM_ST";
constexpr std::size_t SlotCount = 8;
constexpr std::size_t Categories = 0x20;
constexpr std::size_t BaseWeights = 0x40;
constexpr std::size_t CumulativeWeights = 0x50;
constexpr std::size_t SlotFlags = 0x60;
constexpr std::size_t RowFlag = 0x80;
constexpr std::size_t CumulativeFlag = 0x84;
constexpr std::size_t MaxCumulative = 0x88;
constexpr std::size_t Quantities = 0x8A;
constexpr std::size_t IgnoreDiscovery = 0x92;
constexpr std::size_t AwardBucketSize = 6;
constexpr std::int32_t PrivateRowIdBase = 0x6000'0000;

template <typename T>
T Read(std::span<const std::uint8_t> bytes, std::size_t offset) {
    static_assert(std::endian::native == std::endian::little);
    T value;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

bool IsItemCategory(std::uint32_t category) {
    return category == 0 || category == 0x1000'0000 || category == 0x2000'0000 || category == 0x4000'0000;
}

void RequireUnreservedFlag(std::int32_t flag) {
    if ((static_cast<std::uint32_t>(flag) & LootNegativeFlagMask) == LootNegativeFlagTag)
        throw std::runtime_error("掉落表的标记与全掉落的临时标记冲突。");
}

void IsolateSlot(LootSidecarRow& variant, std::size_t selected) {
    for (std::size_t slot = 0; slot < SlotCount; ++slot) {
        if (slot == selected) continue;
        std::fill_n(variant.data.begin() + BaseWeights + 2 * slot, 2, 0);
        std::fill_n(variant.data.begin() + CumulativeWeights + 2 * slot, 2, 0);
    }
}

void PrepareAward(LootSidecarRow& variant, std::size_t slot, std::int32_t rowFlag,
    std::map<std::int32_t, std::size_t>& awardsPerFlag) {
    variant.data[IgnoreDiscovery] |= static_cast<std::uint8_t>(1u << slot);
    const auto slotFlag = Read<std::int32_t>(variant.data, SlotFlags + 4 * slot);
    const auto awardFlag = slotFlag ? slotFlag : rowFlag;
    const auto overflowBucket = awardsPerFlag[awardFlag]++ / AwardBucketSize;
    if (!overflowBucket) return;
    if (awardFlag < -5 || awardFlag >= 0 || overflowBucket > 0xFFFF)
        throw std::runtime_error("掉落表中同一事件标记下的奖励数量超过游戏可处理的上限。");

    // Only the resolver uses this flag to choose a bucket. Restore the exact
    // original flag before passing an award to the native drop queue.
    const auto temporaryFlag = LootNegativeFlagTag | (static_cast<std::uint32_t>(-awardFlag) << 16)
        | static_cast<std::uint32_t>(overflowBucket);
    std::memcpy(variant.data.data() + SlotFlags + 4 * slot, &temporaryFlag, sizeof(temporaryFlag));
}

void ExpandRow(LootAwardPlan& plan, const LootSidecarRow& original,
    std::map<std::int32_t, std::size_t>& awardsPerFlag) {
    const auto rowFlag = Read<std::int32_t>(original.data, RowFlag);
    const auto cumulativeFlag = Read<std::int32_t>(original.data, CumulativeFlag);
    RequireUnreservedFlag(rowFlag);
    RequireUnreservedFlag(cumulativeFlag);
    const bool hasCounter = cumulativeFlag >= 0 && original.data[MaxCumulative] != 0;

    std::array<bool, SlotCount> award{};
    std::array<bool, SlotCount> bookkeeping{};
    for (std::size_t slot = 0; slot < SlotCount; ++slot) {
        RequireUnreservedFlag(Read<std::int32_t>(original.data, SlotFlags + 4 * slot));
        const auto base = Read<std::uint16_t>(original.data, BaseWeights + 2 * slot);
        const auto cumulative = Read<std::uint16_t>(original.data, CumulativeWeights + 2 * slot);
        if (!base && (!hasCounter || !cumulative)) continue;

        const auto itemId = Read<std::int32_t>(original.data, 4 * slot);
        const auto category = Read<std::uint32_t>(original.data, Categories + 4 * slot);
        const auto quantity = original.data[Quantities + slot];
        award[slot] = itemId >= 0 && IsItemCategory(category) && quantity > 0;
        bookkeeping[slot] = hasCounter && itemId == 0 && category == 0xFFFF'FFFF && quantity == 0;
    }
    if (std::ranges::none_of(award, [](bool item) { return item; })) {
        plan.rows.push_back(original);
        return;
    }

    for (std::size_t slot = 0; slot < SlotCount; ++slot) {
        if (!award[slot] && !bookkeeping[slot]) continue;
        auto variant = original;
        IsolateSlot(variant, slot);
        if (award[slot]) PrepareAward(variant, slot, rowFlag, awardsPerFlag);
        plan.rows.push_back(variant);
    }
}

} // namespace

LootAwardPlan BuildLootAwardPlan(std::span<const std::uint8_t> originalTable) {
    if (originalTable.size() < HeaderSize || originalTable[0x2C] != 0
        || Read<std::uint16_t>(originalTable, 8) < 2
        || !std::equal(ParamType.begin(), ParamType.end(), originalTable.begin() + 0xC)
        || originalTable[0xC + ParamType.size()] != 0)
        throw std::runtime_error("掉落表与已验证的游戏版本格式不符。");

    const std::size_t count = Read<std::uint16_t>(originalTable, 0xA);
    const std::size_t firstRecord = HeaderSize + count * DescriptorSize;
    const std::size_t endRecord = firstRecord + count * RowSize;
    const std::size_t nameOffset = Read<std::uint32_t>(originalTable, 0);
    if (!count || originalTable.size() < endRecord || nameOffset < endRecord || nameOffset - endRecord > 16)
        throw std::runtime_error("掉落表的记录范围不完整。");

    struct SourceRow {
        std::int32_t id;
        std::uint32_t offset;
    };
    std::vector<SourceRow> sortedRows;
    sortedRows.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        const std::size_t descriptor = HeaderSize + index * DescriptorSize;
        const auto sourceId = Read<std::int32_t>(originalTable, descriptor);
        const auto offset = Read<std::uint32_t>(originalTable, descriptor + 4);
        if (sourceId < 0 || sourceId >= PrivateRowIdBase || offset != firstRecord + index * RowSize)
            throw std::runtime_error("掉落表的记录索引不符合已验证的布局。");
        sortedRows.push_back({sourceId, offset});
    }
    // The native lookup uses a separate sorted ID index. The source records
    // in the retail parameter itself are not all stored in ascending ID order.
    std::ranges::sort(sortedRows, {}, &SourceRow::id);

    LootAwardPlan plan;
    plan.entries.reserve(count);
    plan.rows.reserve(2 * count);
    std::map<std::int32_t, std::size_t> awardsPerFlag;
    std::int32_t previousId = -1;
    for (const auto& [sourceId, offset] : sortedRows) {
        if (sourceId == previousId)
            throw std::runtime_error("掉落表含有重复的记录编号。");
        if (previousId >= 0 && sourceId - previousId != 1) {
            plan.rows.push_back({LootSidecarSeparator, {}});
            awardsPerFlag.clear();
        }

        plan.entries.push_back({sourceId, static_cast<std::uint32_t>(plan.rows.size())});
        LootSidecarRow original{sourceId, {}};
        std::copy_n(originalTable.begin() + offset, RowSize, original.data.begin());
        ExpandRow(plan, original, awardsPerFlag);
        previousId = sourceId;
    }
    plan.rows.push_back({LootSidecarSeparator, {}});
    return plan;
}

} // namespace dsr
