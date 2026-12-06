#include "FeatureState.hpp"
#include "FeatureCodePatch.hpp"

#include <limits>

namespace dsr {
namespace {

constexpr Address PacerManager = 0x1CF5B78;
constexpr Address NativeFrequency = 0x1CF8EC0;
constexpr Address PacerOrigin = 0x678;
constexpr Address PacerLatestCounter = 0x688;
constexpr Address WorldStepLoad = 0x15CEC9;
constexpr Address WorldStepLiteral = 0x12CCC78;
constexpr std::array<std::uint8_t, 8> StockWorldStepLoad{0xF3, 0x0F, 0x10, 0x35, 0xA7, 0xFD, 0x16, 0x01};
constexpr int NormalSpeed = 10;

using DivisionBytes = std::array<std::uint8_t, 7>;

struct ClockRead {
    Address instruction;
    DivisionBytes original;
    Address arithmeticStart;
    Address arithmeticEnd;
};

// Only these four elapsed-time divisions belong to the frame scheduler. Other
// readers of the shared frequency and the fixed simulation step stay native.
constexpr std::array clockReads{
    ClockRead{0xCE2EB2, {0x48, 0xF7, 0x35, 0x07, 0x60, 0x01, 0x01}, 0xCE2E9B, 0xCE2EB9},
    ClockRead{0xCE348A, {0x48, 0xF7, 0x35, 0x2F, 0x5A, 0x01, 0x01}, 0xCE3478, 0xCE3491},
    ClockRead{0xCE34C0, {0x48, 0xF7, 0x35, 0xF9, 0x59, 0x01, 0x01}, 0xCE34AE, 0xCE34C7},
    ClockRead{0xCE35DA, {0x48, 0xF7, 0x35, 0xDF, 0x58, 0x01, 0x01}, 0xCE35C2, 0xCE35E1},
};

Address AllocateFrequencyCell(const ProcessMemory& memory, HANDLE writer, Address image) {
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const Address granularity = system.dwAllocationGranularity;
    const auto aligned = [granularity](Address address) {
        return (address + granularity - 1) & ~(granularity - 1);
    };
    constexpr Address displacementLimit = std::numeric_limits<std::int32_t>::max();
    const Address first = image + clockReads.front().instruction + DivisionBytes{}.size();
    const Address last = image + clockReads.back().instruction + DivisionBytes{}.size();
    const Address minimum = reinterpret_cast<Address>(system.lpMinimumApplicationAddress);
    const Address maximum = reinterpret_cast<Address>(system.lpMaximumApplicationAddress);
    const Address lower = last > displacementLimit ? std::max(last - displacementLimit, minimum) : minimum;
    const Address upper = std::min(first + displacementLimit, maximum);
    const auto query = memory.Open(PROCESS_QUERY_INFORMATION);

    const auto find = [&](Address start, Address end) -> Address {
        for (Address cursor = aligned(start); cursor < end;) {
            MEMORY_BASIC_INFORMATION region{};
            if (!VirtualQueryEx(query.get(), reinterpret_cast<void*>(cursor), &region, sizeof(region))) break;
            const Address next = reinterpret_cast<Address>(region.BaseAddress) + region.RegionSize;
            if (next <= cursor) break;
            if (region.State == MEM_FREE && next - cursor >= system.dwPageSize) {
                if (void* page = VirtualAllocEx(writer, reinterpret_cast<void*>(cursor), sizeof(std::uint64_t),
                        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
                    return reinterpret_cast<Address>(page);
            }
            cursor = aligned(next);
        }
        return 0;
    };

    if (const auto cell = find(image + Build::ImageSize, upper)) return cell;
    if (const auto cell = find(lower, image)) return cell;
    throw std::runtime_error("无法分配游戏速度参数。");
}

DivisionBytes RedirectedRead(const ClockRead& read, Address image, Address cell) {
    auto bytes = read.original;
    const auto next = static_cast<std::intptr_t>(image + read.instruction + bytes.size());
    const auto displacement = static_cast<std::int32_t>(static_cast<std::intptr_t>(cell) - next);
    std::memcpy(bytes.data() + 3, &displacement, sizeof(displacement));
    return bytes;
}

std::uint64_t ReadCounter(const ProcessMemory& memory, Address address) {
    std::array<std::uint8_t, sizeof(std::uint64_t)> bytes{};
    if (!memory.TryRead(address, bytes))
        throw std::runtime_error("游戏帧计时尚未就绪，请稍后重试。");
    return std::bit_cast<std::uint64_t>(bytes);
}

void WriteCounter(HANDLE writer, Address address, std::uint64_t value) {
    ProcessMemory::Write(writer, address, std::bit_cast<std::array<std::uint8_t, sizeof(value)>>(value));
}

void VerifyClockReads(const ProcessMemory& memory, Address image, Address cell, bool requireRedirected) {
    for (const auto& read : clockReads) {
        DivisionBytes actual{};
        if (!memory.TryRead(image + read.instruction, actual)
            || !((!requireRedirected && actual == read.original)
                || (cell && actual == RedirectedRead(read, image, cell))))
            throw std::runtime_error("游戏帧计时与已验证的版本不符。");
    }
}

void RebaseClock(const ProcessMemory& memory, HANDLE writer, Address image,
    FeatureState::GamePacerClock& clock, std::uint64_t nextFrequency) {
    if (clock.frequency == nextFrequency) return;

    const Address pacer = memory.ReadPointer(image + PacerManager);
    const auto origin = pacer ? ReadCounter(memory, pacer + PacerOrigin) : 0;
    const auto latest = origin ? ReadCounter(memory, pacer + PacerLatestCounter) : 0;
    // During a native reset there is no elapsed time to preserve. A new
    // selection waits until the game has published its first frame sample.
    if ((!origin || !latest) && nextFrequency != clock.stockFrequency)
        throw std::runtime_error("游戏帧计时尚未就绪，请稍后重试。");

    auto newOrigin = origin;
    if (origin && latest) {
        // Like the game's SUB, the unsigned subtraction supports an origin
        // before QPC zero after a long fast interval. Never write its zero sentinel.
        const auto elapsed = latest - origin;
        const auto ticks = static_cast<unsigned __int128>(elapsed) * nextFrequency / clock.frequency;
        if (ticks > std::numeric_limits<std::uint64_t>::max())
            throw std::runtime_error("游戏帧计时尚未就绪，请稍后重试。");
        newOrigin = latest - static_cast<std::uint64_t>(ticks);
        if (!newOrigin) newOrigin = 1;
    }

    WriteCounter(writer, clock.cell, nextFrequency);
    try {
        if (newOrigin != origin) WriteCounter(writer, pacer + PacerOrigin, newOrigin);
    } catch (...) {
        WriteCounter(writer, clock.cell, clock.frequency);
        throw;
    }
    clock.frequency = nextFrequency;
}

}  // namespace

void FeatureState::Operation::ApplyGameSpeed(int value, bool enabled) {
    using namespace feature_detail;
    auto& clock = state.gamePacerClock;
    const bool adjusted = enabled && value != NormalSpeed;
    if ((!adjusted && !clock.cell) || (adjusted && clock.tenths == value)) return;

    // Include each interval from QPC return through division so no thread
    // uses an old elapsed value with the new frequency. Also exclude the
    // native reset and frame publication while rebasing the epoch.
    std::array<CodeRange, clockReads.size() + 2> ranges{};
    for (std::size_t index = 0; index < clockReads.size(); ++index) {
        const auto& read = clockReads[index];
        ranges[index] = {image + read.arithmeticStart, read.arithmeticEnd - read.arithmeticStart};
    }
    ranges[clockReads.size()] = {image + 0xCE2CF0, 0x71};
    ranges.back() = {image + 0xCE3697, 0x18};

    const bool installing = !clock.cell;
    try {
        for (int attempt = 0; attempt < 25; ++attempt) {
            const auto paused = PauseThreadsOutside(memory.ProcessId(), ranges);
            if (!paused) {
                Sleep(1);
                continue;
            }
            if (adjusted && !OfflineFlagsMatch(memory, image))
                throw std::runtime_error("离线会话已变化，请重新启用该功能。");

            if (installing) {
                VerifyClockReads(memory, image, 0, false);
                auto stepLoad = StockWorldStepLoad;
                float step = 0.0f;
                if (!memory.TryRead(image + WorldStepLoad, stepLoad) || stepLoad != StockWorldStepLoad
                    || !memory.TryReadSingle(image + WorldStepLiteral, step) || step != 1.0f / 60.0f)
                    throw std::runtime_error("游戏帧计时与已验证的版本不符。");
                const auto frequency = ReadCounter(memory, image + NativeFrequency);
                if (frequency < 10 || frequency > std::numeric_limits<std::uint64_t>::max() / NormalSpeed)
                    throw std::runtime_error("游戏帧计时尚未就绪，请稍后重试。");
                const Address cell = AllocateFrequencyCell(memory, writer, image);
                try {
                    WriteCounter(writer, cell, frequency);
                } catch (...) {
                    VirtualFreeEx(writer, reinterpret_cast<void*>(cell), 0, MEM_RELEASE);
                    throw;
                }
                clock = {cell, frequency, frequency};
            }

            // Change the instruction operands only at stock frequency. A
            // partial installation or removal then still runs at normal speed.
            if (!adjusted) {
                RebaseClock(memory, writer, image, clock, clock.stockFrequency);
                clock.tenths = NormalSpeed;
            }
            VerifyClockReads(memory, image, clock.cell, clock.frequency != clock.stockFrequency);
            for (const auto& read : clockReads) {
                UpdateCodeSite(memory, writer, image + read.instruction, read.original,
                    RedirectedRead(read, image, clock.cell), adjusted);
            }
            if (adjusted) {
                const auto nextFrequency = clock.stockFrequency * NormalSpeed / static_cast<unsigned>(value);
                RebaseClock(memory, writer, image, clock, nextFrequency);
                clock.tenths = value;
            } else {
                if (!VirtualFreeEx(writer, reinterpret_cast<void*>(clock.cell), 0, MEM_RELEASE))
                    throw std::runtime_error("暂时无法释放游戏速度参数，请稍后重试。");
                clock = {};
            }
            return;
        }
        throw std::runtime_error("游戏正在更新时间，请稍后重试。");
    } catch (...) {
        if (installing && clock.cell) {
            try { ApplyGameSpeed(0, false); }
            catch (...) { /* Retain the cell for a restoration retry. */ }
        }
        throw;
    }
}

}  // namespace dsr
