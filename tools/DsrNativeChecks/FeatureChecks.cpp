#include "NativeFixture.hpp"
#include "LootAwardPlan.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace dsr::checks {
namespace {

constexpr Address MovementTiming = 0x435AE8;
constexpr std::array<std::uint8_t, 16> StockMovementTiming{
    0x7A, 0x07, 0x75, 0x05, 0xF3, 0x0F, 0x10, 0x41,
    0x78, 0xF3, 0x0F, 0x59, 0xF0, 0x45, 0x32, 0xFF,
};

float RunMovementStep(const SessionFixture& fixture, Address animation, float elapsed) {
    // Reproduce the register state immediately before the game's animation timing branch.
    std::array<std::uint8_t, 64> code{
        0x41, 0x57,                         // push r15
        0x48, 0x83, 0xEC, 0x30,             // sub rsp, 0x30
        0x0F, 0x29, 0x74, 0x24, 0x20,       // movaps [rsp+0x20], xmm6
        0x0F, 0x28, 0xF1,                   // movaps xmm6, xmm1
        0xF3, 0x0F, 0x10, 0x81, 0xA8, 0, 0, 0, // movss xmm0, [rcx+0xA8]
        0x0F, 0x2E, 0x05, 0x1F, 0, 0, 0,   // ucomiss xmm0, [rip+0x1F]
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0x0F, 0x28, 0xC6,                   // movaps xmm0, xmm6
        0x0F, 0x28, 0x74, 0x24, 0x20,       // movaps xmm6, [rsp+0x20]
        0x48, 0x83, 0xC4, 0x30,             // add rsp, 0x30
        0x41, 0x5F,                         // pop r15
        0xC3,                               // ret
        0, 0, 0x80, 0x3F,                  // 1.0f
    };
    const auto branch = Get<std::array<std::uint8_t, StockMovementTiming.size()>>(fixture.image, MovementTiming);
    std::memcpy(code.data() + 29, branch.data(), branch.size());
    auto freeCode = [](void* memory) { VirtualFree(memory, 0, MEM_RELEASE); };
    std::unique_ptr<void, decltype(freeCode)> executable(
        VirtualAlloc(nullptr, code.size(), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE), freeCode);
    Expect(executable.get() != nullptr, "Allocate native animation timing test code");
    std::memcpy(executable.get(), code.data(), code.size());
    DWORD previousProtection = 0;
    Expect(VirtualProtect(executable.get(), code.size(), PAGE_EXECUTE_READ, &previousProtection)
        && FlushInstructionCache(GetCurrentProcess(), executable.get(), code.size()),
        "Prepare native animation timing test code for execution");
    return reinterpret_cast<float(*)(Address, float)>(executable.get())(animation, elapsed);
}

void InstallMovementClip(Address entry, Address animation, Address control, Address descriptor,
    Address image, int handle, int animationId) {
    Put(entry, 0, handle);
    Put(entry, 8, control);
    Put(entry, 0x18, animation);
    Put(entry, 0x20, descriptor);
    Put(entry, 0x4C, 2);
    Put(control, 0, image + 0x13460D0);
    Put(control, 0x5C, 1.0f);
    Put(descriptor, 0, animationId);
    Put(descriptor, 8, descriptor + 0x20);
}

void VerifyMovementSpeed(const SessionFixture& fixture) {
    constexpr int controllerOwner = 0x10;
    constexpr int controllerAnimation = 0x18;
    constexpr int controllerLadderAction = 0x48;
    constexpr int playerLadderData = 0x1C8;
    constexpr int ladderCurrentRung = 0x4;
    constexpr int ladderLastRung = 0x8;
    constexpr int ladderActionController = 0x10;
    constexpr int ladderActionPhase = 0x1E0;
    constexpr std::uint8_t noLadderAction = 0xFF;
    constexpr std::uint8_t climbUp = 2;
    constexpr std::uint8_t climbDown = 4;
    constexpr std::uint8_t exitAtTop = 6;
    constexpr std::uint8_t exitAtBottom = 7;
    constexpr int nativeRate = 0x78;
    constexpr int overrideRate = 0xA8;
    constexpr int queuedAnimationDelta = 0x70;
    constexpr int clipElapsed = 0x10;
    constexpr int clipRate = 0x5C;
    constexpr int clipBinding = 0x38;
    constexpr int bindingMotion = 0x18;
    constexpr int motionDuration = 0x14;
    std::array<std::uint8_t, 0x1000> backing{};
    const Address controller = reinterpret_cast<Address>(backing.data());
    const Address animation = controller + 0x100;
    const Address layers = controller + 0x200;
    const Address runningControl = controller + 0x400;
    const Address attackControl = controller + 0x500;
    const Address runningDescriptor = controller + 0x600;
    const Address attackDescriptor = controller + 0x700;
    const Address ladderAction = controller + 0x800;
    const Address ladderData = controller + 0xA00;
    const Address climbBinding = controller + 0xB00;
    const Address climbMotion = controller + 0xC00;

    Put(fixture.image, MovementTiming, StockMovementTiming);
    const Address originalController = Get<Address>(fixture.player, 0x68);
    const Address originalLadderData = Get<Address>(fixture.player, playerLadderData);
    Put(fixture.player, 0x68, controller);
    Put(fixture.player, playerLadderData, ladderData);
    Put(controller, 0, fixture.image + 0x132C258);
    Put(controller, controllerOwner, fixture.player);
    Put(controller, controllerAnimation, animation);
    Put(controller, controllerLadderAction, ladderAction);
    Put(ladderAction, ladderActionController, controller);
    Put(ladderAction, ladderActionPhase, noLadderAction);
    Put(animation, 0, 2);
    Put(animation, 8, layers);
    Put(animation, nativeRate, 0.75f);
    Put(animation, overrideRate, 1.0f);
    InstallMovementClip(layers, animation, runningControl, runningDescriptor, fixture.image, 0x00010000, 130500);
    InstallMovementClip(layers + 0x78, animation, attackControl, attackDescriptor, fixture.image, 0x00010001, 133000);
    Put(runningControl, clipRate, 0.8f);
    Put(attackControl, clipRate, 1.25f);

    auto& session = *fixture.session;
    const auto owner = session.ReadState().player.value();
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 20);
    Expect(Get<float>(animation, overrideRate) == 1.5f && Get<float>(animation, nativeRate) == 0.75f
        && Get<float>(runningControl, clipRate) == 0.8f && Get<float>(attackControl, clipRate) == 1.25f,
        "The actor-wide rate scales walking and attacks while preserving the native and per-clip rates");
    session.MaintainFeatures(session.ReadState());
    Expect(Get<float>(animation, overrideRate) == 1.5f, "Maintenance does not compound the actor-wide rate");

    Put(animation, nativeRate, 0.625f);
    InstallMovementClip(layers + 0x78, animation, attackControl, attackDescriptor, fixture.image, 0x00020001, 130804);
    Put(attackControl, clipRate, 0.9f);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<float>(animation, overrideRate) == 1.25f
        && Get<float>(runningControl, clipRate) == 0.8f && Get<float>(attackControl, clipRate) == 0.9f,
        "Native rate changes rescale the actor-wide rate and a replaced action keeps its base timing");

    Put(animation, overrideRate, 0.75f);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<float>(animation, overrideRate) == 1.5f,
        "A game-supplied override supersedes the saved native rate");
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 0, false);
    Expect(Get<float>(animation, overrideRate) == 0.75f && Get<float>(animation, nativeRate) == 0.625f,
        "Disabling restores the game's last override and preserves its fallback rate");

    Put(animation, overrideRate, 1.0f);
    Put(animation, nativeRate, 0.5f);
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 20);
    Expect(Get<float>(animation, overrideRate) == std::nextafter(1.0f, 2.0f),
        "A calculated unit rate bypasses the native fallback sentinel");
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 10);
    Expect(Get<float>(animation, overrideRate) == 1.0f && Get<float>(animation, nativeRate) == 0.5f,
        "Selecting a one-times multiplier restores the native rate selection");
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 0, false);

    Put(animation, nativeRate, 1.0f);
    Put(animation, overrideRate, 2.0f);
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 5);
    Put(animation, nativeRate, 0.8f);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<float>(animation, overrideRate) == std::nextafter(1.0f, 2.0f),
        "An explicit rate near one stays independent of later native fallback changes");
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 0, false);
    Expect(Get<float>(animation, overrideRate) == 2.0f, "Restore an explicit rate after the fallback changes");

    Put(animation, overrideRate, 1.0f);
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 15);
    Put(animation, nativeRate, 0.0f);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<float>(animation, overrideRate) == 1.0f && Get<float>(animation, nativeRate) == 0.0f,
        "A stopped native action regains its zero-rate playback");
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 0, false);

    Put(animation, nativeRate, 1.0f);
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 200);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<float>(animation, overrideRate) == 20.0f, "The maximum action rate applies and stays at twenty times");
    bool aboveMaximumRejected = false;
    try { session.SetFeature(TrainerFeature::MoveSpeed, owner, 201); }
    catch (const std::out_of_range&) { aboveMaximumRejected = true; }
    Expect(aboveMaximumRejected && Get<float>(animation, overrideRate) == 20.0f,
        "A multiplier above twenty is rejected without changing the active rate");
    constexpr std::array<std::uint8_t, 8> installedBranch{0xFF, 0x15, 0x02, 0, 0, 0, 0xEB, 0x08};
    Expect(Get<std::array<std::uint8_t, 8>>(fixture.image, MovementTiming) == installedBranch
        && Get<Address>(fixture.image, MovementTiming + installedBranch.size()) != 0,
        "Enabling movement installs the animation timing guard");

    constexpr float elapsed = 0.25f;
    constexpr float accelerated = elapsed * 20.0f;
    constexpr float climbStep = 1.0f / 60.0f;
    constexpr float climbEndWindow = 1.0f / 30.0f;
    constexpr float ascentLeadEnd = 7.0f / 60.0f;
    constexpr float climbMiddleAdvance = 0.4f - 0.2f - climbEndWindow;
    constexpr float timingTolerance = 0.000001f;
    const Address action = layers + 0x78;
    Put(attackDescriptor, 0, 130804);
    Put(animation, queuedAnimationDelta, -1.0f);
    Put(ladderData, ladderLastRung, 10);
    Put(ladderData, ladderCurrentRung, 5);
    for (const auto phase : std::array<std::uint8_t, 6>{0, 1, 6, 7, 8, 9}) {
        Put(ladderAction, ladderActionPhase, phase);
        Expect(RunMovementStep(fixture, animation, elapsed) == elapsed,
            "Ladder entry, idle and exit use the stock rate even before their clip binds");
    }
    Put(action, 0x4C, 1);
    Put(attackControl, clipBinding, climbBinding);
    Put(climbBinding, bindingMotion, climbMotion);
    Put(climbMotion, motionDuration, 0.4f);
    Put(attackControl, clipRate, 1.0f);
    Put(attackControl, clipElapsed, 0.2f);
    for (const auto phase : std::array<std::uint8_t, 2>{2, 3}) {
        Put(ladderAction, ladderActionPhase, phase);
        Put(attackDescriptor, 0, phase == climbUp ? 7012 : 7011);
        Put(ladderData, ladderCurrentRung, 8);
        Put(attackControl, clipElapsed, 0.02f);
        Expect(std::abs(RunMovementStep(fixture, animation, climbStep) - (ascentLeadEnd - 0.02f)) < timingTolerance,
            "A fast ascent can shorten the low-motion lead up to the first upward push");
        Put(attackControl, clipElapsed, 0.12f);
        Expect(std::abs(RunMovementStep(fixture, animation, climbStep) - 1.0f / 30.0f) < timingTolerance,
            "The first upward push advances one source sample before releasing the full climb rate");
        Put(attackControl, clipRate, 1.5f);
        Expect(std::abs(RunMovementStep(fixture, animation, climbStep) * 1.5f - 1.0f / 30.0f) < timingTolerance,
            "The ascent ramp accounts for the clip's playback scale");
        Put(attackControl, clipRate, 1.0f);
        Expect(RunMovementStep(fixture, animation, 0.05f) == 0.05f,
            "The ascent ramp keeps a slow frame at least as fast as stock playback");
        Put(attackControl, clipElapsed, 0.2f);
        Expect(std::abs(RunMovementStep(fixture, animation, climbStep) - climbMiddleAdvance) < timingTolerance,
            "Ascending uses the available clip time while preserving the final source frame");
        Put(ladderData, ladderCurrentRung, 9);
        Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
            "Ascending on the last rung before the top uses the stock rate");
    }
    for (const auto phase : std::array<std::uint8_t, 2>{4, 5}) {
        Put(ladderAction, ladderActionPhase, phase);
        Put(attackDescriptor, 0, phase == climbDown ? 7022 : 7021);
        Put(ladderData, ladderCurrentRung, 2);
        Expect(std::abs(RunMovementStep(fixture, animation, climbStep) - climbMiddleAdvance) < timingTolerance,
            "Descending uses the available clip time while preserving the final source frame");
        Put(ladderData, ladderCurrentRung, 1);
        Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
            "Descending on the last rung before the bottom uses the stock rate");
    }
    Put(ladderAction, ladderActionPhase, climbUp);
    Put(attackDescriptor, 0, 7012);
    Put(ladderData, ladderCurrentRung, 1);
    Put(animation, nativeRate, 0.625f);
    session.MaintainFeatures(session.ReadState());
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 50);
    Expect(RunMovementStep(fixture, animation, climbStep) == climbStep * (0.625f * 5.0f),
        "Climbing keeps the selected multiplier above two when the frame fits inside the clip");
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 5);
    Expect(RunMovementStep(fixture, animation, climbStep) == climbStep * (0.625f * 0.5f),
        "Climbing preserves a slowdown inside the clip timing window");
    Put(animation, nativeRate, 1.0f);
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 200);
    Put(attackControl, clipRate, 1.5f);
    Expect(std::abs(RunMovementStep(fixture, animation, climbStep) * 1.5f - climbMiddleAdvance) < timingTolerance,
        "The clip's own playback rate is included when limiting the frame near its end");
    Put(attackControl, clipRate, 1.0f);
    Put(attackControl, clipElapsed, 0.01f);
    Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
        "A repeated rung keeps the stock rate while its new animation blends in");
    Put(attackControl, clipElapsed, 0.36f);
    Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
        "A repeated rung uses the stock rate when a native frame already reaches the end of the timing window");
    Put(attackControl, clipElapsed, 0.30f);
    Expect(std::abs(RunMovementStep(fixture, animation, climbStep) - (0.4f - 0.30f - climbEndWindow)) < timingTolerance,
        "A frame approaching the end of the clip uses only the available time");
    Put(attackControl, clipElapsed, 0.2f);
    for (const float queued : {0.0f, 0.02f}) {
        Put(animation, queuedAnimationDelta, queued);
        Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
            "A pending animation time correction uses the stock rate");
    }
    Put(animation, queuedAnimationDelta, -1.0f);
    Put(attackDescriptor, 0, 7011);
    Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
        "A climb only accelerates once the clip for its current ladder phase is bound");
    Put(attackDescriptor, 0, 7012);
    Put(attackControl, clipBinding, Address{});
    Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
        "A climb uses the stock rate until the motion duration is available");
    Put(attackControl, clipBinding, climbBinding);
    Put(ladderData, ladderCurrentRung, -1);
    Expect(RunMovementStep(fixture, animation, elapsed) == elapsed,
        "A climb uses the stock rate while its current rung is invalid");
    Put(ladderData, ladderCurrentRung, 11);
    Put(ladderAction, ladderActionPhase, climbDown);
    Expect(RunMovementStep(fixture, animation, elapsed) == elapsed,
        "Descending from outside the ladder range uses the stock rate");
    Put(fixture.player, playerLadderData, Address{});
    Expect(RunMovementStep(fixture, animation, elapsed) == elapsed,
        "A climb uses the stock rate until its ladder data is available");
    Put(fixture.player, playerLadderData, ladderData);

    Put(layers, 0x4C, 0);
    Put(ladderData, ladderCurrentRung, 3);
    Put(climbMotion, motionDuration, 0.1f);
    Put(attackControl, clipElapsed, 0.02f);
    constexpr float expectedSlideAdvance = 0.1f - 0.02f - climbStep;
    for (const auto phase : std::array<std::uint8_t, 2>{4, 5}) {
        Put(ladderAction, ladderActionPhase, phase);
        Put(attackDescriptor, 0, phase == climbDown ? 7001 : 7005);
        Expect(std::abs(RunMovementStep(fixture, animation, climbStep) - expectedSlideAdvance) < timingTolerance,
            "A slide repeat accelerates up to the clip's final timing window");
    }
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 20);
    Expect(RunMovementStep(fixture, animation, climbStep) == climbStep * 2.0f,
        "A slide repeat uses the selected rate when the whole step fits");
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 200);
    Put(attackControl, clipElapsed, 0.01f);
    Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
        "A slide starts at the native rate");
    Put(attackControl, clipElapsed, 0.075f);
    Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
        "A slide resumes the native rate before its final frame window");
    Put(attackControl, clipElapsed, 0.02f);
    for (const int rung : {2, 1}) {
        Put(ladderData, ladderCurrentRung, rung);
        Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
            "The last two rungs before the slide landing use the native rate");
    }
    Put(ladderData, ladderCurrentRung, 3);
    Put(layers, 0x4C, 3);
    Put(action, 0x4C, 2);
    Put(runningDescriptor, 0, 7001);
    Expect(std::abs(RunMovementStep(fixture, animation, climbStep) - expectedSlideAdvance) < timingTolerance,
        "A slide repeat can accelerate while blending from the other repeat clip");
    for (const int id : {7000, 7002, 7003, 7004}) {
        Put(runningDescriptor, 0, id);
        Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
            "A slide uses the native rate while blending with entry, release or landing");
    }
    Put(layers, 0x4C, 0);
    for (const int id : {7000, 7002, 7003, 7004}) {
        Put(attackDescriptor, 0, id);
        Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
            "A slide entry, release or landing uses the native rate when played alone");
    }

    struct LadderRepeat {
        std::uint8_t phase;
        int clip;
        int middleRung;
        int finalRung;
        float duration;
        float startWindow;
        float endWindow;
        float middleTime;
    };
    constexpr std::array repeats{
        LadderRepeat{2, 7012, 8, 9, 0.4f, climbStep, climbEndWindow, 0.2f},
        LadderRepeat{3, 7011, 8, 9, 0.4f, climbStep, climbEndWindow, 0.2f},
        LadderRepeat{4, 7022, 2, 1, 0.4f, 0.05f, climbEndWindow, 0.2f},
        LadderRepeat{5, 7021, 2, 1, 0.4f, 0.05f, climbEndWindow, 0.2f},
        LadderRepeat{4, 7001, 3, 2, 0.1f, climbStep, climbStep, 0.02f},
        LadderRepeat{5, 7005, 3, 2, 0.1f, climbStep, climbStep, 0.02f},
    };
    Put(action, 0x4C, 1);
    for (int setting = 5; setting <= 200; ++setting) {
        session.SetFeature(TrainerFeature::MoveSpeed, owner, setting);
        const float requestedStep = climbStep * (static_cast<float>(setting) / 10.0f);
        if (setting == 10) {
            Expect(Get<float>(animation, overrideRate) == 1.0f
                && Get<std::array<std::uint8_t, 16>>(fixture.image, MovementTiming) == StockMovementTiming,
                "One-times ladder speed restores the game's animation timing branch");
        }
        for (const auto& repeat : repeats) {
            Put(ladderAction, ladderActionPhase, repeat.phase);
            Put(attackDescriptor, 0, repeat.clip);
            Put(climbMotion, motionDuration, repeat.duration);
            Put(ladderData, ladderCurrentRung, repeat.middleRung);
            const float deadline = repeat.duration - repeat.endWindow;
            const auto stepAt = [&](float clipTime) {
                Put(attackControl, clipElapsed, clipTime);
                return RunMovementStep(fixture, animation, climbStep);
            };
            const auto require = [&](bool verified, const char* description) {
                if (!verified) throw std::runtime_error(std::string(description) + " for clip "
                    + std::to_string(repeat.clip) + " at speed setting " + std::to_string(setting));
            };
            require(std::abs(stepAt(repeat.middleTime) - std::min(requestedStep, deadline - repeat.middleTime))
                    < timingTolerance,
                "The middle of the ladder clip respects the selected rate and its deadline");
            require(stepAt(repeat.startWindow / 2.0f) == climbStep
                    && stepAt(deadline - climbStep / 2.0f) == climbStep,
                "Ladder animation edges use the native rate");
            if (repeat.phase < climbDown) {
                require(std::abs(stepAt(0.02f) - std::min(requestedStep, ascentLeadEnd - 0.02f)) < timingTolerance,
                    "The ascent lead ends before the first upward push");
                require(std::abs(stepAt(0.12f) - std::min(requestedStep, climbEndWindow)) < timingTolerance,
                    "The initial ascent stays within one source frame");
            }
            Put(ladderData, ladderCurrentRung, repeat.finalRung);
            require(stepAt(repeat.middleTime) == climbStep, "The final rungs use the native rate");
            Put(ladderData, ladderCurrentRung, repeat.middleRung);

            float clipTime = 0.0f;
            int frame = 0;
            for (; frame < 100 && clipTime < repeat.duration; ++frame) {
                const float advance = stepAt(clipTime);
                const float nextTime = clipTime + advance;
                require(std::isfinite(nextTime) && nextTime > clipTime,
                    "Each frame advances the ladder clip without stalling");
                if (std::abs(advance - climbStep) >= timingTolerance) {
                    const float windowEnd = repeat.phase < climbDown && clipTime < ascentLeadEnd
                        ? ascentLeadEnd : deadline;
                    require(clipTime >= repeat.startWindow - timingTolerance
                            && nextTime <= windowEnd + timingTolerance && advance <= requestedStep + timingTolerance,
                        "A scaled frame remains within its clip window and selected rate");
                }
                clipTime = nextTime;
            }
            require(clipTime >= repeat.duration, "The repeat clip completes at every selected rate");
            if (setting == 200 && repeat.phase < climbDown) {
                require(frame <= 8, "The steady ascent at maximum speed finishes within eight frames");
            }
            if (setting == 200 && repeat.duration == 0.1f) {
                require(frame <= 4, "The steady slide at maximum speed finishes within four frames");
            }
        }
        for (const auto phase : {exitAtTop, exitAtBottom}) {
            Put(ladderAction, ladderActionPhase, phase);
            Put(attackDescriptor, 0, phase == exitAtTop ? 7013 : 7023);
            Expect(RunMovementStep(fixture, animation, climbStep) == climbStep,
                "Dismount uses the native rate at every movement setting");
        }
    }

    Put(runningDescriptor, 0, 130500);
    Put(layers, 0x4C, 2);
    Put(action, 0x4C, 2);
    Put(ladderAction, ladderActionPhase, noLadderAction);
    for (const int id : {7000, 7001, 7002, 7003, 7004, 7005, 7010, 7011, 7012, 7013, 7014,
            7020, 7021, 7022, 7023, 7024, 7030, 7031, 7033, 7035, 7036, 7037, 7038,
            7040, 7041, 7043, 7045, 7046, 7047, 7048}) {
        Put(attackDescriptor, 0, id);
        Expect(RunMovementStep(fixture, animation, elapsed) == elapsed,
            "Attached ladder animations use the stock rate even when the native phase has cleared");
    }
    for (const int id : {7039, 7050, 7051, 7052, 7060}) {
        Put(attackDescriptor, 0, id);
        Expect(RunMovementStep(fixture, animation, elapsed) == accelerated,
            "Detached falls and unrelated animations use the selected rate without an active ladder phase");
    }
    Put(attackDescriptor, 0, 7051);
    Put(ladderAction, ladderActionPhase, exitAtBottom);
    Expect(RunMovementStep(fixture, animation, elapsed) == elapsed,
        "The native ladder phase takes precedence over other playing clips");
    Put(attackDescriptor, 0, 130804);
    Put(ladderAction, ladderActionController, animation);
    Expect(RunMovementStep(fixture, animation, elapsed) == accelerated,
        "An exit phase from a ladder action owned by a different controller is ignored");
    Put(ladderAction, ladderActionController, controller);
    Put(attackDescriptor, 0, 7011);
    Put(ladderAction, ladderActionPhase, exitAtTop);
    Expect(RunMovementStep(fixture, animation, elapsed) == elapsed,
        "The top exit uses the stock rate even before its clip replaces the climb");
    Put(attackDescriptor, 0, 7002);
    Put(ladderAction, ladderActionPhase, noLadderAction);
    Expect(RunMovementStep(fixture, animation, elapsed) == elapsed,
        "The slide landing clip keeps the stock rate after the exit phase has cleared");
    Put(attackDescriptor, 0, 130804);
    Expect(RunMovementStep(fixture, animation, elapsed) == accelerated,
        "The next ordinary action after the slide landing regains the selected rate");
    Put(attackDescriptor, 0, 7570);
    Expect(RunMovementStep(fixture, animation, elapsed) == elapsed,
        "The Homeward Bone animation uses the stock rate even at the maximum action multiplier");
    Put(attackDescriptor, 0, 7501);
    Expect(RunMovementStep(fixture, animation, elapsed) == accelerated,
        "An ordinary consumable animation retains the selected rate");
    Put(attackDescriptor, 0, 7024);
    Put(action, 0x4C, 1);
    Expect(RunMovementStep(fixture, animation, elapsed) == elapsed,
        "A newly queued exit already uses the stock rate");
    Put(action, 0x18, controller);
    Expect(RunMovementStep(fixture, animation, elapsed) == accelerated,
        "A ladder exit associated with a different animation object is ignored");
    Put(action, 0x18, animation);
    Put(attackDescriptor, 8, Address{});
    Expect(RunMovementStep(fixture, animation, elapsed) == accelerated,
        "An unbound exit descriptor does not affect playback");
    Put(attackDescriptor, 8, attackDescriptor + 0x20);
    Put(action, 0x4C, 4);
    Expect(RunMovementStep(fixture, animation, elapsed) == accelerated,
        "Action speed resumes as soon as the ladder exit retires");
    Put(action, 0x4C, 2);
    Put(animation, nativeRate, 0.625f);
    Expect(RunMovementStep(fixture, animation, elapsed) == elapsed * 0.625f,
        "An exit uses the current native fallback while a trainer override is active");
    Put(animation, nativeRate, 1.0f);
    Put(animation, overrideRate, 0.75f);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<float>(animation, overrideRate) == 15.0f
        && RunMovementStep(fixture, animation, elapsed) == elapsed * 0.75f,
        "An exit preserves a game-supplied override instead of forcing the native fallback");
    session.SetFeature(TrainerFeature::MoveSpeed, owner, 0, false);
    Expect(Get<float>(animation, overrideRate) == 0.75f
        && Get<std::array<std::uint8_t, 16>>(fixture.image, MovementTiming) == StockMovementTiming
        && RunMovementStep(fixture, animation, elapsed) == elapsed * 0.75f,
        "Disabling the maximum action rate restores normal playback and the stock timing branch");
    Put(animation, overrideRate, 1.0f);
    Put(attackDescriptor, 0, 130804);

    session.SetFeature(TrainerFeature::MoveSpeed, owner, 15);
    Put(fixture.camera, Build::FollowCameraTarget, Address{});
    session.MaintainFeatures(session.ReadState());
    Expect(Get<float>(animation, overrideRate) == 1.0f && session.IsFeatureActive(TrainerFeature::MoveSpeed),
        "An offline title transition restores the current actor rate and keeps the request");
    Put(fixture.camera, Build::FollowCameraTarget, fixture.player);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<float>(animation, overrideRate) == 1.5f, "Returning from the title reapplies the actor-wide rate");

    Put(fixture.login, Build::LoggedIn, std::uint8_t{1});
    session.MaintainFeatures(session.ReadState());
    Expect(Get<float>(animation, overrideRate) == 1.0f && !session.HasActiveFeatures() && !session.HasSuspendedFeatures(),
        "A verified online login restores the actor-wide rate and clears the request");
    Put(fixture.login, Build::LoggedIn, std::uint8_t{0});
    session.MaintainFeatures(session.ReadState());
    Expect(Get<float>(animation, overrideRate) == 1.0f && !session.IsFeatureActive(TrainerFeature::MoveSpeed),
        "Returning offline does not reapply the actor-wide rate");

    session.SetFeature(TrainerFeature::MoveSpeed, owner, 15);
    Put(controller, controllerOwner, Address{});
    Put(fixture.login, Build::LoggedIn, std::uint8_t{1});
    session.MaintainFeatures(session.ReadState());
    Expect(session.HasPendingOfflineRestoration() && !session.IsFeatureActive(TrainerFeature::MoveSpeed)
        && Get<float>(animation, overrideRate) == 1.5f,
        "An unavailable controller owner defers restoration without a stale write");
    Put(controller, controllerOwner, fixture.player);
    Put(fixture.login, Build::LoggedIn, std::uint8_t{0});
    session.MaintainFeatures(session.ReadState());
    Expect(!session.HasPendingOfflineRestoration() && Get<float>(animation, overrideRate) == 1.0f,
        "Restoration completes when the same controller becomes available");

    session.SetFeature(TrainerFeature::MoveSpeed, owner, 15);
    Put(fixture.data, Build::PlayerData, fixture.anotherWallet);
    Put(animation, overrideRate, 0.875f);
    session.MaintainFeatures(session.ReadState());
    Expect(session.IsFeatureActive(TrainerFeature::MoveSpeed) && !session.HasSuspendedFeatures()
        && Get<float>(animation, overrideRate) == 0.875f * 1.5f,
        "A ready replacement character receives the selected speed using its own baseline");
    session.DisableFeatures();
    Expect(Get<float>(animation, overrideRate) == 0.875f,
        "Disabling after an owner change restores the replacement character's rate");
    Put(fixture.data, Build::PlayerData, fixture.wallet);
    Put(fixture.player, playerLadderData, originalLadderData);
    Put(fixture.player, 0x68, originalController);
}

int InstallParam(Address manager, int slot, int descriptorOffset, Address table, std::string_view title, int count, int size) {
    const int firstRow = 0x30 + count * 12;
    Put(table, 0, firstRow + count * size);
    Put(table, 0xA, static_cast<std::uint16_t>(count));
    std::memcpy(reinterpret_cast<void*>(table + 0xC), title.data(), title.size());
    for (int index = 0; index < count; ++index) {
        Put(table, 0x34 + index * 12, firstRow + index * size);
    }
    Put(manager, slot, manager + descriptorOffset);
    Put(manager + descriptorOffset, 0x38, table);
    return firstRow;
}

void VerifyOfflineProofRollback(const SessionFixture& fixture) {
    using enum TrainerFeature;
    constexpr int characterFlags = 0x524;
    constexpr int staminaAndItems = 0x0100'0400;
    constexpr int unrelatedChange = 0x200;
    constexpr int magic = 0x1C77E5E;
    constexpr int oneHit = 0x1C77E5A;
    constexpr std::array selected{InfiniteStamina, InfiniteItems, InfiniteMagic, OneHitKill};
    auto& session = *fixture.session;
    const auto owner = session.ReadState().player.value();
    const int originalFlags = Get<int>(fixture.player, characterFlags);
    const int originalStamina = Get<int>(fixture.player, Build::Stamina);
    const auto inventoryBranch = [&] {
        return Get<std::array<std::uint8_t, 5>>(fixture.image, InventoryUseBranch);
    };
    for (const auto feature : selected) session.SetFeature(feature, owner);
    Expect(Get<int>(fixture.player, characterFlags) == (originalFlags | staminaAndItems)
        && inventoryBranch() == ProtectedInventoryUseBranch
        && Get<std::uint8_t>(fixture.image, magic) == 1 && Get<std::uint8_t>(fixture.image, oneHit) == 1,
        "Stamina, items, magic and one-hit overrides are in place before losing offline proof");

    Put(fixture.world, Build::Player, Address{});
    Put(fixture.login, Build::LoggedIn, std::uint8_t{1});
    const auto unavailable = session.ReadState();
    Expect(unavailable.mode == SessionMode::Online && !unavailable.player, "A verified login can coexist with an unavailable actor");
    session.MaintainFeatures(unavailable);
    Expect(Get<std::uint8_t>(fixture.image, magic) == 0 && Get<std::uint8_t>(fixture.image, oneHit) == 0
        && inventoryBranch() == StockInventoryUseBranch,
        "Inventory use code and global magic and one-hit bytes restore without an actor");
    Expect(session.HasActiveFeatures() && Get<int>(fixture.player, characterFlags) == (originalFlags | staminaAndItems),
        "Deferred actor flag rollback keeps ownership without writing to an unavailable owner");
    for (const auto feature : selected) {
        Expect(!session.IsFeatureActive(feature) && !session.IsFeatureSuspended(feature),
            "A verified online login clears requested toggles even while cleanup is pending");
    }

    Put(fixture.login, Build::LoggedIn, std::uint8_t{0});
    session.MaintainFeatures(session.ReadState());
    Expect(session.HasActiveFeatures(), "Returning offline without the actor keeps its pending rollback");
    Put(fixture.player, characterFlags, originalFlags | staminaAndItems | unrelatedChange);
    Put(fixture.world, Build::Player, fixture.player);
    session.MaintainFeatures(session.ReadState());
    Expect(!session.HasActiveFeatures() && Get<int>(fixture.player, characterFlags) == (originalFlags | unrelatedChange),
        "Returning original owner restores only its trainer-owned flag bits");

    Put(fixture.player, Build::Stamina, 37);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<int>(fixture.player, Build::Stamina) == 37
        && Get<int>(fixture.player, characterFlags) == (originalFlags | unrelatedChange)
        && Get<std::uint8_t>(fixture.image, magic) == 0 && Get<std::uint8_t>(fixture.image, oneHit) == 0,
        "Returning offline does not reapply global or actor overrides");
    Put(fixture.player, Build::Stamina, originalStamina);
    Put(fixture.player, characterFlags, originalFlags);

    session.SetFeature(InfiniteStamina, owner);
    session.SetFeature(InfiniteMagic, owner);
    const auto staleOffline = session.ReadState();
    const int capturedFlags = Get<int>(fixture.player, characterFlags);
    Put(fixture.camera, Build::FollowCameraTarget, Address{});
    Put(fixture.login, Build::LoggedIn, std::uint8_t{1});
    session.MaintainFeatures(staleOffline);
    Expect(session.HasPendingOfflineRestoration() && !session.IsFeatureActive(InfiniteStamina)
        && Get<int>(fixture.player, characterFlags) == capturedFlags && Get<std::uint8_t>(fixture.image, magic) == 0,
        "A stale Offline snapshot cannot bypass shared cleanup or force a write while the camera is unavailable");

    const int replacementFlags = capturedFlags | unrelatedChange;
    Put(fixture.player, characterFlags, replacementFlags);
    Put(fixture.data, Build::PlayerData, fixture.anotherWallet);
    Put(fixture.camera, Build::FollowCameraTarget, fixture.player);
    const auto replacement = session.ReadState();
    Expect(replacement.mode == SessionMode::Online && replacement.player
        && replacement.player->player == owner.player && replacement.player->playerData == fixture.anotherWallet,
        "The replacement character reuses the actor address with a different PlayerData address");
    session.MaintainFeatures(replacement);
    Expect(!session.HasActiveFeatures() && Get<int>(fixture.player, characterFlags) == replacementFlags,
        "The replacement owner's flags are left intact when the pending stale-owner entry is retired");

    Put(fixture.login, Build::LoggedIn, std::uint8_t{0});
    Put(fixture.data, Build::PlayerData, fixture.wallet);
    Put(fixture.player, Build::Stamina, originalStamina);
    Put(fixture.player, characterFlags, originalFlags);

    session.SetFeature(InfiniteItems, owner);
    Put(fixture.image, Build::LoginManager, Address{});
    Put(fixture.world, Build::Player, Address{});
    session.MaintainFeatures(session.ReadState());
    Expect(inventoryBranch() == StockInventoryUseBranch && session.IsFeatureSuspended(InfiniteItems),
        "Unknown session with unavailable player restores inventory code and remembers the selection");
    Put(fixture.image, Build::LoginManager, fixture.login);
    Put(fixture.world, Build::Player, fixture.player);
    session.MaintainFeatures(session.ReadState());
    Expect(inventoryBranch() == ProtectedInventoryUseBranch && session.IsFeatureActive(InfiniteItems)
        && !session.IsFeatureSuspended(InfiniteItems),
        "Offline owner return reapplies the selected inventory protection");
    session.SetFeature(InfiniteItems, owner, 0, false);
    Expect(inventoryBranch() == StockInventoryUseBranch && Get<int>(fixture.player, characterFlags) == originalFlags,
        "Reapplied inventory protection restores after toggling off");
}

void VerifyReloadContinuity(const SessionFixture& fixture) {
    using enum TrainerFeature;
    constexpr int characterFlags = 0x524;
    constexpr int staminaProtection = 0x400;
    constexpr int magic = 0x1C77E5E;
    constexpr int oneHit = 0x1C77E5A;
    auto& session = *fixture.session;
    const auto owner = session.ReadState().player.value();
    const int initialFlags = Get<int>(fixture.player, characterFlags);
    const int initialStamina = Get<int>(fixture.player, Build::Stamina);
    const int originalSouls = Get<int>(fixture.wallet, Build::Souls);

    session.SetFeature(InfiniteStamina, owner);
    session.SetFeature(InfiniteMagic, owner);
    session.SetFeature(OneHitKill, owner);
    session.SetFeature(SetSouls, owner, 13);
    Expect(Get<int>(fixture.wallet, Build::Souls) == 13, "A manual soul edit takes effect before loading");

    Put(fixture.camera, Build::FollowCameraTarget, Address{});
    Put(fixture.image, Build::DataManager, Address{});
    Put(fixture.image, Build::NetworkManager, Address{});
    Put(fixture.image, Build::LoginManager, Address{});
    const auto loading = session.ReadState();
    Expect(loading.mode == SessionMode::Unknown && !loading.player, "Loading can hide both the actor and all network evidence");
    session.MaintainFeatures(loading);
    Expect(session.HasSuspendedFeatures() && session.IsFeatureSuspended(InfiniteStamina)
        && session.IsFeatureSuspended(InfiniteMagic) && session.IsFeatureSuspended(OneHitKill)
        && !session.IsFeatureSuspended(SetSouls) && !session.IsFeatureActive(InfiniteMagic)
        && Get<int>(fixture.player, characterFlags) == (initialFlags | staminaProtection)
        && Get<std::uint8_t>(fixture.image, magic) == 0 && Get<std::uint8_t>(fixture.image, oneHit) == 0,
        "A temporary reload remembers continuous choices and restores shared changes without writing to an unavailable actor");
    session.CancelSuspendedFeature(OneHitKill);
    Expect(!session.IsFeatureSuspended(OneHitKill), "A suspended choice is cancellable during loading");

    std::array<std::uint8_t, 0x1000> backing{};
    const Address replacementActor = reinterpret_cast<Address>(backing.data());
    constexpr int replacementFlags = 0x20;
    Put(replacementActor, characterFlags, replacementFlags);
    Put(replacementActor, Build::Health, 0);
    Put(replacementActor, Build::MaxHealth, 500);
    Put(replacementActor, Build::Stamina, 15);
    Put(replacementActor, Build::MaxStamina, 100);
    Put(fixture.world, Build::Player, replacementActor);
    Put(fixture.camera, Build::FollowCameraTarget, replacementActor);
    Put(fixture.image, Build::DataManager, fixture.data);
    Put(fixture.image, Build::NetworkManager, fixture.network);
    Put(fixture.image, Build::LoginManager, fixture.login);
    Put(fixture.network, Build::NetworkEnabled, std::uint8_t{1});
    Put(fixture.wallet, Build::Souls, 47);

    const auto transition = session.ReadState();
    Expect(!transition.CanWrite(), "A scripted transition with network enabled remains write-blocked");
    session.MaintainFeatures(transition);
    Expect(session.IsFeatureSuspended(InfiniteStamina) && session.IsFeatureSuspended(InfiniteMagic)
        && Get<int>(replacementActor, characterFlags) == replacementFlags
        && Get<std::uint8_t>(fixture.image, magic) == 0,
        "An ambiguous network transition keeps choices suspended without applying them");

    Put(fixture.network, Build::NetworkEnabled, std::uint8_t{0});
    session.MaintainFeatures(session.ReadState());
    Expect(session.IsFeatureSuspended(InfiniteStamina) && Get<int>(replacementActor, characterFlags) == replacementFlags
        && Get<int>(replacementActor, Build::Stamina) == 15 && Get<std::uint8_t>(fixture.image, magic) == 0,
        "Offline proof alone does not resume writes before a living actor is ready");

    const int departingFlags = Get<int>(fixture.player, characterFlags);
    Put(replacementActor, Build::Health, 300);
    session.MaintainFeatures(session.ReadState());
    Expect(!session.HasSuspendedFeatures() && session.IsFeatureActive(InfiniteStamina)
        && session.IsFeatureActive(InfiniteMagic) && !session.IsFeatureActive(OneHitKill)
        && Get<int>(replacementActor, characterFlags) == (replacementFlags | staminaProtection)
        && Get<int>(replacementActor, Build::Stamina) == 100 && Get<std::uint8_t>(fixture.image, magic) == 1
        && Get<int>(fixture.player, characterFlags) == departingFlags
        && Get<std::uint8_t>(fixture.image, oneHit) == 0 && Get<int>(fixture.wallet, Build::Souls) == 47,
        "Selected persistent features resume on the rebuilt actor without replaying a soul edit or cancelled choice");

    constexpr int nativeReplacementFlags = 0x10 | staminaProtection;
    Put(replacementActor, characterFlags, nativeReplacementFlags);
    Put(fixture.data, Build::PlayerData, fixture.anotherWallet);
    session.MaintainFeatures(session.ReadState());
    Expect(session.IsFeatureActive(InfiniteStamina) && session.IsFeatureActive(InfiniteMagic)
        && Get<int>(replacementActor, characterFlags) == nativeReplacementFlags,
        "An immediate offline identity change at the same actor address uses the current player's native flags");
    session.DisableFeatures();
    Expect(!session.HasActiveFeatures() && !session.HasSuspendedFeatures()
        && Get<int>(replacementActor, characterFlags) == nativeReplacementFlags
        && Get<std::uint8_t>(fixture.image, magic) == 0,
        "Disabling after rebind preserves the replacement actor's preexisting protection");

    session.SetFeature(InfiniteMagic, session.ReadState().player.value());
    Put(fixture.image, Build::LoginManager, Address{});
    session.MaintainFeatures(session.ReadState());
    Expect(!session.HasActiveFeatures() && session.IsFeatureSuspended(InfiniteMagic),
        "Temporary loss of network evidence can leave only a suspended choice");
    Put(fixture.image, Build::LoginManager, fixture.login);
    Put(fixture.login, Build::LoggedIn, std::uint8_t{1});
    session.MaintainFeatures(session.ReadState());
    Expect(!session.HasSuspendedFeatures(), "A verified login cancels choices that were already suspended");
    Put(fixture.login, Build::LoggedIn, std::uint8_t{0});
    session.MaintainFeatures(session.ReadState());
    Expect(!session.HasActiveFeatures() && Get<std::uint8_t>(fixture.image, magic) == 0,
        "Returning offline after a verified login does not replay suspended choices");

    Put(fixture.data, Build::PlayerData, fixture.wallet);
    Put(fixture.world, Build::Player, fixture.player);
    Put(fixture.camera, Build::FollowCameraTarget, fixture.player);
    Put(fixture.player, Build::Stamina, initialStamina);
    Put(fixture.player, characterFlags, initialFlags);
    Put(fixture.wallet, Build::Souls, originalSouls);
}

void VerifyLavaTickBranches(const SessionFixture& fixture, Address lavaTick) {
    constexpr Address nativeAttack = 0x402B85, nativeNoAttackId = 0x402B8D, nextEffect = 0x402B9D;
    // Replace the three continuations in the synthetic image so each branch can return to the test.
    constexpr std::array<std::uint8_t, 5> processAttack{0x31, 0xC0, 0x5F, 0x5B, 0xC3};
    constexpr std::array<std::uint8_t, 8> skipAttack{0xB8, 1, 0, 0, 0, 0x5F, 0x5B, 0xC3};
    Put(fixture.image, nativeAttack, processAttack);
    Put(fixture.image, nativeNoAttackId, processAttack);
    Put(fixture.image, nextEffect, skipAttack);
    const Address entry = fixture.image + lavaTick;

    std::array<std::uint8_t, 25> code{
        0x53, 0x57,                         // push rbx; push rdi
        0x48, 0x89, 0xC8,                   // mov rax, rcx (effect row)
        0x48, 0x89, 0xD7,                   // mov rdi, rdx (effect container)
        0x4C, 0x89, 0xC3,                   // mov rbx, r8 (active effect node)
        0xFF, 0x25, 0, 0, 0, 0,             // jmp [rip]
    };
    std::memcpy(code.data() + 17, &entry, sizeof(entry));
    auto freeCode = [](void* memory) { VirtualFree(memory, 0, MEM_RELEASE); };
    std::unique_ptr<void, decltype(freeCode)> executable(
        VirtualAlloc(nullptr, code.size(), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE), freeCode);
    Expect(executable.get() != nullptr, "Allocate native lava tick test code");
    std::memcpy(executable.get(), code.data(), code.size());
    DWORD previousProtection{};
    Expect(VirtualProtect(executable.get(), code.size(), PAGE_EXECUTE_READ, &previousProtection)
        && FlushInstructionCache(GetCurrentProcess(), executable.get(), code.size()),
        "Prepare the synthetic lava tick caller for execution");
    const auto imageCode = reinterpret_cast<void*>(entry);
    const std::size_t imageCodeSize = nextEffect + skipAttack.size() - lavaTick;
    Expect(VirtualProtect(imageCode, imageCodeSize, PAGE_EXECUTE_READWRITE, &previousProtection),
        "Prepare the synthetic lava tick dispatch for execution");
    auto restoreCode = [&](void* memory) {
        DWORD ignored{};
        VirtualProtect(memory, imageCodeSize, previousProtection, &ignored);
    };
    const std::unique_ptr<void, decltype(restoreCode)> restore(imageCode, restoreCode);
    Expect(FlushInstructionCache(GetCurrentProcess(), imageCode, imageCodeSize),
        "Publish the synthetic lava tick continuations");

    std::array<std::uint8_t, 0x170> effectRow{};
    std::array<std::uint8_t, 0x50> effectNode{};
    std::array<std::uint8_t, 0x20> effectContainer{};
    const auto row = reinterpret_cast<Address>(effectRow.data());
    const auto node = reinterpret_cast<Address>(effectNode.data());
    const auto container = reinterpret_cast<Address>(effectContainer.data());
    const auto tick = reinterpret_cast<int(*)(Address, Address, Address)>(executable.get());
    Put(row, 0x156, std::uint8_t{142});
    Put(container, 0x18, fixture.player);
    Put(node, 0x30, 4030);
    Put(row, 0x98, 5090);
    Expect(tick(row, container, node) == 1, "The local player skips the ordinary lava tick");
    Put(node, 0x30, 4031);
    Put(row, 0x98, 5091);
    Expect(tick(row, container, node) == 1, "The local player also skips the ring-piercing lava tick");
    Put(container, 0x18, fixture.camera);
    Expect(tick(row, container, node) == 0, "Another actor continues through vanilla lava damage");
    Put(container, 0x18, fixture.player);
    Put(node, 0x30, 5000);
    Expect(tick(row, container, node) == 0, "An unrelated effect of this type keeps its attack");
}

void VerifyStatusAndOneHit(const SessionFixture& fixture) {
    constexpr int oneHit = 0x1C77E5A;
    constexpr Address hitDispatch = 0x3C403D;
    constexpr std::array<std::uint8_t, 19> stockHitInstructions{
        0x8B, 0xD0, 0x85, 0xC0, 0x0F, 0x84, 0xDA, 0x00, 0x00, 0x00,
        0x83, 0xEA, 0x01, 0x0F, 0x84, 0xBC, 0x00, 0x00, 0x00,
    };
    constexpr Address lavaTick = 0x402B77;
    constexpr std::array<std::uint8_t, 14> stockLavaInstructions{
        0x80, 0xB8, 0x56, 0x01, 0x00, 0x00, 0x8E, 0x75, 0x1D, 0x48, 0x85, 0xC0, 0x74, 0x08,
    };
    constexpr Address oldProjectileGuard = 0x3C406A;
    constexpr std::array<std::uint8_t, 15> stockProjectileInstructions{
        0x4C, 0x89, 0x74, 0x24, 0x38, 0x4C, 0x8B, 0xB3, 0x38, 0x01, 0x00, 0x00, 0x49, 0x8B, 0xCE,
    };
    constexpr std::array<std::uint8_t, 6> hitBranch{0xFF, 0x25, 0, 0, 0, 0};
    constexpr std::array<std::uint8_t, 5> hitPadding{0x90, 0x90, 0x90, 0x90, 0x90};
    constexpr int managerRva = 0x1C7E000;
    constexpr int remaining = 0x418;
    constexpr int limit = 0x428;
    constexpr int effectContext = 0x278;
    constexpr int nativeProtection = 0x2A7;
    constexpr int characterFlags = 0x524;
    constexpr int graceTimer = 0x8B0;
    constexpr int effectRows = 850;
    constexpr int effectRowSize = 0x170;
    constexpr int firstResonanceRow = 37;
    constexpr int resonanceRows = 5;
    constexpr int durationField = 8;
    constexpr std::array damageFields{0x38, 0x3C, 0x40, 0x44};
    constexpr int statusField = 0x161;
    constexpr int terrainField = 0x158;
    constexpr int linkedEffectField = 0x124;
    constexpr int poisonBuildupField = 0xCC;
    constexpr int terrainPoisonTriggerRow = 390, terrainPoisonEffectRow = 391, otherPoisonEffectRow = 384;
    constexpr std::uint8_t poisonAndToxic = 0x0C;
    constexpr std::uint8_t bleed = 0x10;
    constexpr std::uint8_t curse = 0x20;
    constexpr std::uint8_t allStatuses = poisonAndToxic | bleed | curse;
    constexpr std::uint8_t unrelatedEffectFlag = 0x80;
    constexpr std::uint8_t scriptedInvincibility = 0x08;
    constexpr std::uint8_t unrelatedProtection = 0x24;
    auto& session = *fixture.session;
    const auto owner = session.ReadState().player.value();
    Put(fixture.image, hitDispatch, stockHitInstructions);
    Put(fixture.image, lavaTick, stockLavaInstructions);
    Put(fixture.image, oldProjectileGuard, stockProjectileInstructions);
    const auto hitInstructions = [&] {
        return Get<std::array<std::uint8_t, stockHitInstructions.size()>>(fixture.image, hitDispatch);
    };
    const auto lavaInstructions = [&] {
        return Get<std::array<std::uint8_t, stockLavaInstructions.size()>>(fixture.image, lavaTick);
    };
    const auto lavaGuardInstalled = [&] {
        return Get<std::array<std::uint8_t, hitBranch.size()>>(fixture.image, lavaTick) == hitBranch
            && Get<Address>(fixture.image, lavaTick + hitBranch.size()) != 0;
    };
    const auto hitGuardInstalled = [&] {
        return Get<std::array<std::uint8_t, hitBranch.size()>>(fixture.image, hitDispatch) == hitBranch
            && Get<Address>(fixture.image, hitDispatch + hitBranch.size()) != 0
            && Get<std::array<std::uint8_t, hitPadding.size()>>(
                fixture.image, hitDispatch + hitBranch.size() + sizeof(Address)) == hitPadding
            && Get<std::array<std::uint8_t, stockProjectileInstructions.size()>>(
                fixture.image, oldProjectileGuard) == stockProjectileInstructions;
    };
    Put(fixture.image, oneHit, std::uint8_t{0});
    session.SetFeature(TrainerFeature::OneHitKill, owner);
    Expect(Get<std::uint8_t>(fixture.image, oneHit) == 1, "Player damage switch on");
    session.SetFeature(TrainerFeature::OneHitKill, owner, 0, false);
    Expect(Get<std::uint8_t>(fixture.image, oneHit) == 0, "Player damage switch restores");

    std::array<std::uint8_t, 0x2000> parameter{};
    const Address manager = reinterpret_cast<Address>(parameter.data());
    constexpr int effectSlot = 0x450;
    constexpr int effectDescriptorOffset = 0x600;
    std::vector<std::uint8_t> effectData(0x4EDF0);
    const Address effects = reinterpret_cast<Address>(effectData.data());
    const int firstEffectRow = InstallParam(manager, effectSlot, effectDescriptorOffset, effects,
        "SP_EFFECT_PARAM_ST", effectRows, effectRowSize);
    Put(effects, 0, static_cast<int>(effectData.size()));
    const auto effectRecord = [&](int index) { return firstEffectRow + index * effectRowSize; };
    for (int index = 0; index < resonanceRows; ++index) {
        const int row = firstResonanceRow + index;
        Put(effects, 0x30 + row * 12, 40 + index);
        Put(effects, effectRecord(row) + durationField, index == 0 ? 1.0f : 4.0f);
        for (const int field : damageFields) Put(effects, effectRecord(row) + field, 1.0f);
        Put(effects, effectRecord(row) + 0x13E, std::uint16_t{110});
        Put(effects, effectRecord(row) + 0x156, static_cast<std::uint8_t>(137 + index));
    }

    const auto priorContext = Get<Address>(fixture.player, effectContext);
    std::array<std::uint8_t, 0x90> nativeEffects{};
    const Address context = reinterpret_cast<Address>(nativeEffects.data());
    const Address effectNode = context + 0x40;
    Put(effectNode, 0, 0.75f);
    Put(effectNode, 4, 1.0f);
    Put(effectNode, 0x38, effects + effectRecord(firstResonanceRow));
    Put(fixture.player, effectContext, context);

    struct TerrainRow { int index, id; std::uint8_t priority; };
    constexpr std::array terrainTargets{
        TerrainRow{378, 4002, 5}, TerrainRow{379, 4003, 6}, TerrainRow{394, 4100, 4},
    };
    for (const auto& [index, id, priority] : terrainTargets) {
        Put(effects, 0x30 + index * 12, id);
        const int record = effectRecord(index);
        Put(effects, record + 0x13E, std::uint16_t{1000});
        Put(effects, record + 0x140, priority);
        Put(effects, record + terrainField, std::uint8_t{4});
    }
    Put(effects, effectRecord(377) + terrainField, std::uint8_t{4});
    for (const auto& [row, id] : std::array{
        std::pair{terrainPoisonTriggerRow, 4020}, std::pair{terrainPoisonEffectRow, 4021},
        std::pair{otherPoisonEffectRow, 4012},
    }) Put(effects, 0x30 + row * 12, id);
    const int terrainPoisonLink = effectRecord(terrainPoisonTriggerRow) + linkedEffectField;
    Put(effects, effectRecord(terrainPoisonTriggerRow) + durationField, 0.055f);
    Put(effects, terrainPoisonLink, 4021);
    Put(effects, effectRecord(terrainPoisonEffectRow) + poisonBuildupField, 3);
    Put(effects, effectRecord(otherPoisonEffectRow) + poisonBuildupField, 15);
    for (const int row : {terrainPoisonEffectRow, otherPoisonEffectRow}) {
        Put(effects, effectRecord(row) + 0x13E, std::uint16_t{10004});
        Put(effects, effectRecord(row) + 0x156, std::uint8_t{2});
    }
    Put(effects, effectRecord(firstResonanceRow - 1) + statusField, allStatuses);
    for (const int field : damageFields) Put(effects, effectRecord(firstResonanceRow - 1) + field, 1.0f);
    auto expectedEffects = effectData;
    const Address priorManager = Get<Address>(fixture.image, managerRva);
    Put(fixture.image, managerRva, manager);
    const auto verifyEffects = [&](std::uint8_t selected, bool terrainEnabled, const char* description,
        int damageRow = -1, float damageMultiplier = 1.0f) {
        auto expected = expectedEffects;
        const Address expectedTable = reinterpret_cast<Address>(expected.data());
        if (selected || damageMultiplier != 1.0f)
            Put(expectedTable, effectRecord(firstResonanceRow) + durationField, 4.0f);
        for (int index = 0; index < resonanceRows; ++index) {
            const int row = firstResonanceRow + index;
            const int record = effectRecord(row);
            expected[record + statusField] |= selected;
            if (row == damageRow) {
                for (const int field : damageFields) Put(expectedTable, record + field, damageMultiplier);
            }
        }
        if (terrainEnabled) {
            for (const auto& target : terrainTargets) expected[effectRecord(target.index) + terrainField] = 0;
            Put(expectedTable, terrainPoisonLink, -1);
        }
        Expect(effectData == expected, description);
    };
    const auto setResistance = [&](int type, int current, int maximum) {
        Put(fixture.player, remaining + type * 4, current);
        Put(fixture.player, limit + type * 4, maximum);
    };
    const auto hasResistance = [&](int type, int current, int maximum) {
        return Get<int>(fixture.player, remaining + type * 4) == current
            && Get<int>(fixture.player, limit + type * 4) == maximum;
    };
    for (int type = 0; type < 4; ++type) setResistance(type, 27 + type, 100 + type);

    const auto emptyEffectList = nativeEffects;
    session.SetFeature(TrainerFeature::PoisonImmunity, owner);
    verifyEffects(poisonAndToxic, false, "Poison immunity sets both native bits and extends the default duration");
    Expect(session.IsFeatureActive(TrainerFeature::PoisonImmunity) && session.IsFeaturePending(TrainerFeature::PoisonImmunity)
        && nativeEffects == emptyEffectList,
        "The original gap allows arming without modifying the empty native effect list");

    Put(context, 8, effectNode);
    session.MaintainFeatures(session.ReadState());
    Expect(session.IsFeaturePending(TrainerFeature::PoisonImmunity)
        && Get<float>(effectNode, 0) == 0.75f && Get<float>(effectNode, 4) == 1.0f,
        "An old one-second node keeps immunity pending and retains its cached duration");
    Put(effectNode, 0, 3.75f);
    Put(effectNode, 4, 4.0f);
    Put(effectNode, 0x14, std::uint32_t{1});
    session.MaintainFeatures(session.ReadState());
    Expect(session.IsFeaturePending(TrainerFeature::PoisonImmunity), "An inactive renewed node does not confirm immunity");
    Put(effectNode, 0x14, std::uint32_t{0});
    Put(effectNode, 0, 0.0f);
    session.MaintainFeatures(session.ReadState());
    Expect(session.IsFeaturePending(TrainerFeature::PoisonImmunity), "An expired renewed node does not confirm immunity");
    Put(effectNode, 0, 3.75f);
    const auto initialEffects = nativeEffects;
    session.MaintainFeatures(session.ReadState());
    Expect(!session.IsFeaturePending(TrainerFeature::PoisonImmunity) && nativeEffects == initialEffects,
        "A renewed active effect confirms immunity without rewriting the native effect node");

    session.SetFeature(TrainerFeature::BleedImmunity, owner);
    verifyEffects(poisonAndToxic | bleed, false, "Bleed immunity adds only the native bleed bit");
    session.SetFeature(TrainerFeature::CurseImmunity, owner);
    verifyEffects(allStatuses, false, "Curse immunity adds only the native curse bit");
    for (int type = 0; type < 4; ++type)
        Expect(hasResistance(type, 27 + type, 100 + type), "Enabling immunity leaves existing buildup and resistance intact");

    const int firstStatusField = effectRecord(firstResonanceRow) + statusField;
    Put(effects, firstStatusField, static_cast<std::uint8_t>(allStatuses | unrelatedEffectFlag));
    expectedEffects[firstStatusField] = unrelatedEffectFlag;
    setResistance(0, 55, 105);
    session.MaintainFeatures(session.ReadState());
    Expect(hasResistance(0, 55, 105), "Maintenance preserves native changes to buildup and resistance");
    verifyEffects(allStatuses, false, "Maintenance preserves neighboring flags in the effect byte");
    session.SetFeature(TrainerFeature::PoisonImmunity, owner, 0, false);
    verifyEffects(bleed | curse, false, "Disabling poison restores its bits and retains the shared duration");

    session.DisableFeatures();
    verifyEffects(0, false, "Disabling all immunity restores the original bits and duration and preserves the unrelated flag");
    Expect(hasResistance(0, 55, 105) && hasResistance(1, 28, 101)
        && hasResistance(2, 29, 102) && hasResistance(3, 30, 103),
        "Disabling immunity preserves native status buildup and resistance values");
    Expect(Get<int>(fixture.player, Build::Health) == owner.health
        && Get<Address>(fixture.player, effectContext) == context && nativeEffects == initialEffects,
        "Status immunity preserves health and effects already in progress");

    using enum TrainerFeature;
    Put(effectNode, 0, 0.0f);
    const auto expiredEffect = nativeEffects;
    session.SetFeature(StatusImmunity, owner);
    verifyEffects(allStatuses, false, "Standalone status immunity sets all four native immunity flags");
    Expect(session.IsFeatureActive(StatusImmunity) && session.IsFeaturePending(StatusImmunity)
        && !session.IsFeatureActive(TerrainImmunity) && !session.IsFeatureActive(NoHit)
        && hitInstructions() == stockHitInstructions && lavaInstructions() == stockLavaInstructions
        && nativeEffects == expiredEffect,
        "Status immunity awaits the native carrier without enabling terrain or hit protection");
    Put(effectNode, 0, 3.75f);
    session.MaintainFeatures(session.ReadState());
    Expect(!session.IsFeaturePending(StatusImmunity) && nativeEffects == initialEffects
        && Get<int>(fixture.player, Build::Health) == owner.health,
        "A renewed carrier confirms standalone status immunity without changing effects or health");
    for (int type = 0; type < 4; ++type)
        Expect(hasResistance(type, type == 0 ? 55 : 27 + type, type == 0 ? 105 : 100 + type),
            "Standalone status immunity preserves existing buildup and resistance");

    session.SetFeature(BleedImmunity, owner);
    session.SetFeature(StatusImmunity, owner, 0, false);
    verifyEffects(bleed, false, "Turning off combined status immunity preserves an independent bleed request");
    session.SetFeature(StatusImmunity, owner);
    session.SetFeature(BleedImmunity, owner, 0, false);
    verifyEffects(allStatuses, false, "Releasing an independent bleed request preserves combined status immunity");
    session.SetFeature(StatusImmunity, owner, 0, false);
    verifyEffects(0, false, "The last status request restores the original effect parameters");

    const int originalFlags = Get<int>(fixture.player, characterFlags);
    const auto originalProtection = Get<std::uint8_t>(fixture.player, nativeProtection);
    const auto originalGrace = Get<float>(fixture.player, graceTimer);
    const auto hasNativeProtection = [&](int protection, float grace) {
        return Get<std::uint8_t>(fixture.player, nativeProtection) == protection
            && Get<float>(fixture.player, graceTimer) == grace;
    };
    Put(fixture.player, nativeProtection, unrelatedProtection);
    Put(fixture.player, graceTimer, 0.25f);
    const int reducedHealth = owner.maxHealth - 10;
    const int reducedStamina = owner.maxStamina - 20;
    Put(fixture.player, Build::Health, reducedHealth);
    Put(fixture.player, Build::Stamina, reducedStamina);
    Put(effects, terrainPoisonLink, 4012);
    const auto mismatchedPoisonEffects = effectData;
    bool rejectedPoisonLink = false;
    try { session.SetFeature(TerrainImmunity, owner); }
    catch (const std::runtime_error&) { rejectedPoisonLink = true; }
    Expect(rejectedPoisonLink && !session.IsFeatureActive(TerrainImmunity),
        "Standalone terrain immunity rejects an unexpected poison source link");
    Expect(effectData == mismatchedPoisonEffects && lavaInstructions() == stockLavaInstructions,
        "An unexpected poison source leaves the parameter table and lava instructions intact");
    Put(effects, terrainPoisonLink, 4021);

    auto mismatchedLavaInstructions = stockLavaInstructions;
    mismatchedLavaInstructions.front() = 0x90;
    Put(fixture.image, lavaTick, mismatchedLavaInstructions);
    bool rejectedLavaDispatch = false;
    try { session.SetFeature(TerrainImmunity, owner); }
    catch (const std::runtime_error&) { rejectedLavaDispatch = true; }
    Expect(rejectedLavaDispatch, "Standalone terrain immunity rejects an unexpected lava dispatch");
    Expect(!session.IsFeatureActive(TerrainImmunity) && lavaInstructions() == mismatchedLavaInstructions,
        "A failed lava guard leaves the feature inactive and preserves the unexpected code");
    verifyEffects(0, false, "A failed lava guard restores terrain slowdown and the poison source link");
    Put(fixture.image, lavaTick, stockLavaInstructions);

    session.SetFeature(TerrainImmunity, owner);
    verifyEffects(0, true, "Terrain immunity disables the stock terrain slowdown and poison source link only");
    Expect(hasResistance(0, 55, 105) && hasResistance(1, 28, 101)
        && hasResistance(2, 29, 102) && hasResistance(3, 30, 103) && nativeEffects == initialEffects,
        "Standalone terrain immunity preserves existing buildup, resistance and active effects");
    Expect(Get<int>(fixture.player, characterFlags) == originalFlags
        && Get<int>(fixture.player, Build::Health) == reducedHealth && hasNativeProtection(unrelatedProtection, 0.25f),
        "Terrain immunity leaves health and native damage protection unchanged");
    Expect(lavaGuardInstalled() && hitInstructions() == stockHitInstructions,
        "Standalone terrain immunity protects against lava and keeps the ordinary hit dispatcher unchanged");
    VerifyLavaTickBranches(fixture, lavaTick);
    Put(fixture.world, Build::Player, Address{0});
    Put(fixture.image, Build::LoginManager, Address{0});
    session.MaintainFeatures(session.ReadState());
    Expect(session.IsFeatureSuspended(TerrainImmunity) && !session.IsFeatureActive(TerrainImmunity)
        && lavaInstructions() == stockLavaInstructions && hitInstructions() == stockHitInstructions,
        "Standalone terrain immunity releases the lava guard while offline proof is unavailable");
    verifyEffects(0, false, "Temporary offline loss restores standalone terrain movement and the poison source link");
    Put(fixture.world, Build::Player, fixture.player);
    Put(fixture.image, Build::LoginManager, fixture.login);
    session.MaintainFeatures(session.ReadState());
    Expect(!session.HasSuspendedFeatures() && session.IsFeatureActive(TerrainImmunity)
        && lavaGuardInstalled() && hitInstructions() == stockHitInstructions,
        "Returning offline resumes standalone terrain and lava protection");
    verifyEffects(0, true, "Returning offline resumes standalone terrain movement and poison protection");
    session.SetFeature(TerrainImmunity, owner, 0, false);
    verifyEffects(0, false, "Disabling terrain immunity restores the complete parameter table");
    Expect(lavaInstructions() == stockLavaInstructions, "Disabling standalone terrain immunity restores lava ticks");

    session.SetFeature(InfiniteHealth, owner);
    Expect(Get<int>(fixture.player, Build::Stamina) == reducedStamina && hasNativeProtection(unrelatedProtection, 0.25f),
        "Standalone infinite health leaves stamina and native invincibility unchanged");
    Expect(hitInstructions() == stockHitInstructions, "Standalone health protection leaves native hit instructions unchanged");
    Expect(lavaInstructions() == stockLavaInstructions, "Standalone health protection leaves lava attacks enabled");
    session.SetFeature(InfiniteStamina, owner);
    Put(effectNode, 0, 0.0f);
    session.SetFeature(PoisonImmunity, owner);
    session.SetFeature(TerrainImmunity, owner);
    const auto terrainLavaInstructions = lavaInstructions();
    session.SetFeature(NoHit, owner);
    Expect(session.IsFeatureActive(NoHit) && session.IsFeaturePending(NoHit) && !session.IsFeaturePending(TerrainImmunity),
        "The composite switch waits for its status components independently of terrain immunity");
    Expect(hitGuardInstalled(), "The composite switch immediately installs scoped hit protection at the shared dispatcher");
    Expect(lavaGuardInstalled() && lavaInstructions() == terrainLavaInstructions,
        "The composite switch shares the existing terrain lava guard");
    const auto activeHitInstructions = hitInstructions();
    const auto activeLavaInstructions = lavaInstructions();
    verifyEffects(allStatuses, true, "The composite switch enables all four native status flags and terrain immunity");
    Expect(Get<int>(fixture.player, characterFlags) == (originalFlags | 0x440)
        && Get<int>(fixture.player, Build::Health) == owner.maxHealth
        && hasNativeProtection(unrelatedProtection, 0.25f),
        "The composite leaves the blanket rejection bit and the game's scripted protection and grace time unchanged");
    Put(effectNode, 0, 3.75f);
    Put(fixture.player, graceTimer, 0.125f);
    session.MaintainFeatures(session.ReadState());
    Expect(!session.IsFeaturePending(NoHit) && hasNativeProtection(unrelatedProtection, 0.125f),
        "Maintenance confirms status protection and leaves the game's grace countdown unchanged");
    Expect(hitInstructions() == activeHitInstructions, "Maintenance preserves the installed hit protection");
    Expect(lavaInstructions() == activeLavaInstructions, "Maintenance preserves the installed lava protection");
    session.SetFeature(NoHit, owner, 0, false);
    Expect(!session.IsFeatureActive(NoHit) && session.IsFeatureActive(InfiniteHealth)
        && session.IsFeatureActive(InfiniteStamina) && session.IsFeatureActive(PoisonImmunity)
        && session.IsFeatureActive(TerrainImmunity),
        "The composite switch clears its own request while preserving individual requests");
    verifyEffects(poisonAndToxic, true, "Disabling the composite switch preserves independent poison and terrain immunity");
    Expect(Get<int>(fixture.player, characterFlags) == (originalFlags | 0x440),
        "Disabling the composite switch preserves previously selected health and stamina switches");
    Expect(hasNativeProtection(unrelatedProtection, 0.125f),
        "Disabling the composite leaves the game's scripted protection and remaining grace time unchanged");
    Expect(hitInstructions() == stockHitInstructions,
        "Disabling the composite restores original hit instructions while standalone protection remains active");
    Expect(lavaInstructions() == terrainLavaInstructions,
        "Disabling the composite preserves the independently enabled lava guard");
    session.SetFeature(TerrainImmunity, owner, 0, false);
    Expect(lavaInstructions() == stockLavaInstructions,
        "Releasing the last terrain request restores lava ticks");
    session.DisableFeatures();
    verifyEffects(0, false, "Disconnect restores the remaining status immunity");
    Expect(Get<int>(fixture.player, characterFlags) == originalFlags, "Disconnect restores the independent character flags");

    Put(fixture.player, Build::Health, reducedHealth);
    Put(fixture.player, Build::Stamina, reducedStamina);
    session.SetFeature(NoHit, owner);
    Expect(Get<int>(fixture.player, characterFlags) == (originalFlags | 0x440)
        && Get<int>(fixture.player, Build::Health) == owner.maxHealth
        && Get<int>(fixture.player, Build::Stamina) == owner.maxStamina,
        "The composite alone enables hit, health and stamina protection and fills both meters");
    Expect(lavaGuardInstalled(), "The composite alone installs the terrain lava guard");
    const auto compositeLavaInstructions = lavaInstructions();
    session.SetFeature(InfiniteHealth, owner);
    session.SetFeature(InfiniteStamina, owner);
    session.SetFeature(BleedImmunity, owner);
    session.SetFeature(TerrainImmunity, owner);
    session.SetFeature(InfiniteHealth, owner, 0, false);
    session.SetFeature(InfiniteStamina, owner, 0, false);
    session.SetFeature(TerrainImmunity, owner, 0, false);
    session.SetFeature(StatusImmunity, owner);
    session.SetFeature(StatusImmunity, owner, 0, false);
    verifyEffects(allStatuses, true, "Changing individual switches while the composite is active preserves its immunity");
    Expect(!session.IsFeatureActive(StatusImmunity), "God Mode retains immunity after the separate status request is cleared");
    Expect(lavaInstructions() == compositeLavaInstructions,
        "Releasing the independent terrain request preserves composite lava protection");
    Put(fixture.player, Build::Health, reducedHealth);
    Put(fixture.player, Build::Stamina, reducedStamina);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<int>(fixture.player, characterFlags) == (originalFlags | 0x440)
        && Get<int>(fixture.player, Build::Health) == owner.maxHealth
        && Get<int>(fixture.player, Build::Stamina) == owner.maxStamina,
        "The composite maintains both meters after their standalone requests are turned off");
    session.SetFeature(InfiniteStamina, owner);
    session.SetFeature(StatusImmunity, owner);
    session.SetFeature(NoHit, owner, 0, false);
    Expect(session.IsFeatureActive(StatusImmunity), "Disabling God Mode preserves a separate status immunity request");
    verifyEffects(allStatuses, false, "Standalone status immunity outlives the composite switch");
    session.SetFeature(StatusImmunity, owner, 0, false);
    verifyEffects(bleed, false, "An individual bleed request made after enabling the composite remains active");
    Expect(session.IsFeatureActive(InfiniteStamina) && Get<int>(fixture.player, characterFlags) == (originalFlags | 0x400),
        "Disabling the composite keeps only the independently requested stamina protection");
    Expect(lavaInstructions() == stockLavaInstructions,
        "Releasing the last composite request restores the original lava ticks");

    session.SetFeature(NoHit, owner);
    session.DisableFeatures();
    verifyEffects(0, false, "Disconnect restores the status and terrain parameters even when requests overlap");
    Expect(!session.HasActiveFeatures() && Get<int>(fixture.player, characterFlags) == originalFlags,
        "Disconnect clears both composite and individual ownership");
    Expect(hitInstructions() == stockHitInstructions, "Disconnect restores the original hit instructions");
    Expect(lavaInstructions() == stockLavaInstructions, "Disconnect restores the original lava ticks");

    Put(fixture.player, nativeProtection,
        static_cast<std::uint8_t>(unrelatedProtection | scriptedInvincibility));
    Put(fixture.player, graceTimer, 1.25f);
    session.SetFeature(NoHit, owner);
    Expect(hasNativeProtection(unrelatedProtection | scriptedInvincibility, 1.25f),
        "Enabling the composite preserves existing scripted invincibility and grace time");
    Put(fixture.player, nativeProtection, unrelatedProtection);
    Put(fixture.player, graceTimer, 0.0f);
    Put(fixture.player, characterFlags, originalFlags | 0x4C0);
    session.MaintainFeatures(session.ReadState());
    Expect(hasNativeProtection(unrelatedProtection, 0.0f)
        && Get<int>(fixture.player, characterFlags) == (originalFlags | 0x4C0),
        "The composite honors game changes to native protection, grace and the blanket rejection bit");
    session.SetFeature(NoHit, owner, 0, false);
    Expect(hasNativeProtection(unrelatedProtection, 0.0f)
        && Get<int>(fixture.player, characterFlags) == (originalFlags | 0x80),
        "Disabling the composite preserves the game's latest protection and blanket rejection bit");
    Put(fixture.player, characterFlags, originalFlags);

    session.SetFeature(NoHit, owner);
    session.SetFeature(BleedImmunity, owner);
    Put(fixture.world, Build::Player, Address{0});
    Put(fixture.image, Build::LoginManager, Address{0});
    session.MaintainFeatures(session.ReadState());
    Expect(session.HasPendingOfflineRestoration() && !session.IsFeatureActive(NoHit)
        && session.IsFeatureSuspended(NoHit) && session.IsFeatureSuspended(BleedImmunity)
        && !session.IsFeatureSuspended(TerrainImmunity) && !session.IsFeatureSuspended(InfiniteHealth)
        && hasNativeProtection(unrelatedProtection, 0.0f),
        "Temporary loss of the actor defers rollback while keeping only explicit choices");
    Expect(hitInstructions() == stockHitInstructions,
        "Loss of offline proof removes hit protection while actor restoration waits");
    Expect(lavaInstructions() == stockLavaInstructions,
        "Loss of offline proof restores lava ticks even while actor restoration waits");
    verifyEffects(0, false, "Temporary loss of the actor restores shared status and terrain changes");
    Put(fixture.player, nativeProtection,
        static_cast<std::uint8_t>(unrelatedProtection | scriptedInvincibility));
    Put(fixture.player, graceTimer, 1.75f);
    Put(fixture.world, Build::Player, fixture.player);
    Put(fixture.image, Build::LoginManager, fixture.login);
    session.MaintainFeatures(session.ReadState());
    Expect(!session.HasSuspendedFeatures() && session.IsFeatureActive(NoHit) && session.IsFeatureActive(BleedImmunity)
        && !session.IsFeatureActive(TerrainImmunity) && hasNativeProtection(unrelatedProtection | scriptedInvincibility, 1.75f),
        "Returning to a ready offline actor resumes the composite and its separately selected component");
    Expect(hitGuardInstalled(), "Returning offline installs the shared hit protection again");
    Expect(lavaGuardInstalled(), "Returning offline installs the lava protection again");
    verifyEffects(allStatuses, true, "Resuming the composite reapplies status and terrain changes");
    session.SetFeature(NoHit, owner, 0, false);
    Expect(hasNativeProtection(unrelatedProtection | scriptedInvincibility, 1.75f),
        "Disabling the resumed composite leaves protection granted by the game during loading intact");
    Expect(hitInstructions() == stockHitInstructions, "Disabling the resumed composite restores the original hits");
    Expect(lavaInstructions() == stockLavaInstructions, "Disabling the resumed composite restores the original lava ticks");
    verifyEffects(bleed, false, "Disabling the resumed composite preserves the independent bleed choice");
    session.DisableFeatures();
    verifyEffects(0, false, "Disconnect clears the resumed independent status choice");

    Put(effectNode, 0x38, effects + effectRecord(firstResonanceRow + resonanceRows - 1));
    session.SetFeature(PoisonImmunity, owner);
    verifyEffects(poisonAndToxic, false, "Immunity is also available when a resonance level replaces the default effect");
    Expect(!session.IsFeaturePending(PoisonImmunity), "The already-active four-second resonance level confirms immunity");
    Put(fixture.world, Build::Player, Address{});
    Put(fixture.image, Build::LoginManager, Address{});
    session.MaintainFeatures(session.ReadState());
    verifyEffects(0, false, "Loss of offline proof restores native status flags and duration without an actor");
    Expect(!session.HasActiveFeatures() && hasResistance(0, 55, 105) && hasResistance(1, 28, 101),
        "Status restoration completes without writing to an unavailable actor");
    Expect(session.IsFeatureSuspended(PoisonImmunity), "Status immunity remains selected after its shared data is restored");
    session.CancelSuspendedFeature(PoisonImmunity);

    Put(fixture.world, Build::Player, fixture.player);
    Put(fixture.image, Build::LoginManager, fixture.login);
    session.MaintainFeatures(session.ReadState());
    verifyEffects(0, false, "Returning offline does not reapply cancelled status immunity");

    session.SetFeature(PoisonImmunity, owner);
    Put(manager + effectDescriptorOffset, 0x38, Address{});
    Put(fixture.image, Build::LoginManager, Address{});
    bool restoreDeferred = false;
    try { session.MaintainFeatures(session.ReadState()); }
    catch (const std::runtime_error&) { restoreDeferred = true; }
    Expect(restoreDeferred && session.HasPendingOfflineRestoration() && !session.IsFeatureActive(PoisonImmunity)
        && session.IsFeatureSuspended(PoisonImmunity),
        "An unavailable effect table defers restoration and suspends the request");
    verifyEffects(poisonAndToxic, false, "An unavailable effect table is left intact until its identity can be checked");
    Put(manager + effectDescriptorOffset, 0x38, effects);
    Put(fixture.image, Build::LoginManager, fixture.login);
    session.MaintainFeatures(session.ReadState());
    Expect(!session.HasPendingOfflineRestoration() && !session.HasSuspendedFeatures()
        && session.IsFeatureActive(PoisonImmunity),
        "Restoration completes before the selected feature resumes");
    verifyEffects(poisonAndToxic, false, "Status immunity resumes once the effect table is available");
    session.DisableFeatures();
    verifyEffects(0, false, "Disabling the resumed feature restores the original effect table");

    constexpr int primaryDamageRow = firstResonanceRow + resonanceRows - 1;
    constexpr int backupDamageRow = firstResonanceRow + 1;
    std::array<std::uint8_t, 0x48> backupNativeEffect{};
    const Address backupNode = reinterpret_cast<Address>(backupNativeEffect.data());
    Put(backupNode, 0, 3.75f);
    Put(backupNode, 4, 4.0f);
    Put(backupNode, 0x38, effects + effectRecord(backupDamageRow));
    Put(context, 8, Address{});
    session.SetFeature(PlayerDamageMultiplier, owner, 1000);
    verifyEffects(0, false, "Without a carrier the damage rates stay neutral", -1, 100.0f);
    Expect(session.IsFeaturePending(PlayerDamageMultiplier), "The damage multiplier waits for a native resonance carrier");

    Put(context, 8, effectNode);
    Put(effectNode, 0x40, backupNode);
    session.MaintainFeatures(session.ReadState());
    verifyEffects(0, false, "With two active resonance rows only the first carrier contributes the maximum rate",
        primaryDamageRow, 100.0f);
    Expect(session.IsFeatureActive(PlayerDamageMultiplier) && !session.IsFeaturePending(PlayerDamageMultiplier),
        "An active four-second resonance confirms the damage multiplier");
    session.MaintainFeatures(session.ReadState());
    verifyEffects(0, false, "Maintenance preserves the chosen multiplier without compounding it", primaryDamageRow, 100.0f);
    session.SetFeature(PlayerDamageMultiplier, owner, 1);
    verifyEffects(0, false, "Changing the multiplier while active applies the minimum 0.1 rate", primaryDamageRow, 0.1f);

    Put(effectNode, 0, 0.0f);
    session.MaintainFeatures(session.ReadState());
    verifyEffects(0, false, "When the first carrier expires its rates restore and the next carrier takes over",
        backupDamageRow, 0.1f);
    Put(backupNode, 0, 0.0f);
    session.MaintainFeatures(session.ReadState());
    verifyEffects(0, false, "Once both carriers expire all damage rates restore", -1, 0.1f);
    Expect(session.IsFeaturePending(PlayerDamageMultiplier), "An expired resonance carrier leaves damage pending");
    Put(backupNode, 0, 3.75f);
    session.MaintainFeatures(session.ReadState());

    session.SetFeature(PoisonImmunity, owner);
    verifyEffects(poisonAndToxic, false, "Poison immunity and player damage can share the resonance effect", backupDamageRow, 0.1f);
    session.SetFeature(PlayerDamageMultiplier, owner, 10);
    verifyEffects(poisonAndToxic, false, "Unity restores stock damage while poison immunity retains the shared duration");
    session.SetFeature(PlayerDamageMultiplier, owner, 25);
    session.SetFeature(PoisonImmunity, owner, 0, false);
    verifyEffects(0, false, "Disabling poison preserves the multiplier and its shared duration", backupDamageRow, 2.5f);

    Put(fixture.image, Build::LoginManager, Address{});
    session.MaintainFeatures(session.ReadState());
    verifyEffects(0, false, "Loss of offline proof restores the original damage rates and duration");
    Expect(session.IsFeatureSuspended(PlayerDamageMultiplier), "The damage multiplier remains selected during a transient load");
    Put(fixture.image, Build::LoginManager, fixture.login);
    session.MaintainFeatures(session.ReadState());
    Expect(session.IsFeatureActive(PlayerDamageMultiplier) && !session.IsFeatureSuspended(PlayerDamageMultiplier),
        "The damage multiplier resumes when the offline actor is ready");
    verifyEffects(0, false, "Resuming restores the chosen damage rate", backupDamageRow, 2.5f);
    session.SetFeature(PlayerDamageMultiplier, owner, 0, false);
    verifyEffects(0, false, "Disabling the last resonance user restores the entire parameter table");

    Put(fixture.player, effectContext, priorContext);
    Put(fixture.player, nativeProtection, originalProtection);
    Put(fixture.player, graceTimer, originalGrace);
    Put(fixture.image, managerRva, priorManager);
}

void VerifyMaxItemDiscovery(const SessionFixture& fixture) {
    constexpr int managerRva = 0x1C7E000;
    constexpr int itemLotRows = 1536;
    constexpr int itemLotRowSize = 0x94;
    constexpr int humanityOffset = 0x84;
    constexpr int discoveryCache = 0x5FC;
    constexpr int bonusOffset = 0x1A2B18C;
    constexpr int rowLookup = 0x52C980;
    constexpr int awardDispatch = 0x3F4F30;
    constexpr std::uint32_t originalBonus = 0x40000000; // 2.0f
    constexpr std::uint32_t forcedBonus = 0x461C3790; // 9997.890625f
    constexpr auto feature = TrainerFeature::MaxItemDiscovery;
    using Jump = std::array<std::uint8_t, 2>;
    using LookupBytes = std::array<std::uint8_t, 15>;
    using DispatchBytes = std::array<std::uint8_t, 16>;
    struct DiscoveryBranch {
        int rva;
        Jump original, forced;
    };
    constexpr std::array branches{
        DiscoveryBranch{0x2E293A, {0x74, 0x16}, {0xEB, 0x0E}},
        DiscoveryBranch{0x2E295D, {0x77, 0x76}, {0xEB, 0x6E}},
    };
    constexpr LookupBytes originalLookup{
        0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20,
    };
    constexpr DispatchBytes originalDispatch{
        0x80, 0x3D, 0x8D, 0x51, 0x88, 0x01, 0x00, 0x74, 0x0C, 0x84, 0xD2, 0x74, 0x08, 0x49, 0x8B, 0xD0,
    };
    for (const auto& branch : branches) {
        Put(fixture.image, branch.rva - 1, std::uint8_t{0xA5});
        Put(fixture.image, branch.rva, branch.original);
        Put(fixture.image, branch.rva + 2, std::uint8_t{0x5A});
    }
    Put(fixture.image, bonusOffset - 1, std::uint8_t{0xA5});
    Put(fixture.image, bonusOffset, originalBonus);
    Put(fixture.image, bonusOffset + sizeof(originalBonus), std::uint8_t{0x5A});
    Put(fixture.image, rowLookup - 1, std::uint8_t{0xA5});
    Put(fixture.image, rowLookup, originalLookup);
    Put(fixture.image, rowLookup + originalLookup.size(), std::uint8_t{0x5A});
    Put(fixture.image, awardDispatch - 1, std::uint8_t{0xA5});
    Put(fixture.image, awardDispatch, originalDispatch);
    Put(fixture.image, awardDispatch + originalDispatch.size(), std::uint8_t{0x5A});
    const auto verifyBranches = [&](bool forced, const char* description) {
        for (const auto& branch : branches) {
            Expect(Get<Jump>(fixture.image, branch.rva) == (forced ? branch.forced : branch.original)
                && Get<std::uint8_t>(fixture.image, branch.rva - 1) == 0xA5
                && Get<std::uint8_t>(fixture.image, branch.rva + 2) == 0x5A, description);
        }
    };
    const auto verifyPatch = [&](bool forced, const char* description) {
        verifyBranches(forced, description);
        Expect(Get<std::uint32_t>(fixture.image, bonusOffset) == (forced ? forcedBonus : originalBonus)
            && Get<std::uint8_t>(fixture.image, bonusOffset - 1) == 0xA5
            && Get<std::uint8_t>(fixture.image, bonusOffset + sizeof(originalBonus)) == 0x5A, description);
    };
    const auto verifyAwardCode = [&](bool active, const char* description) {
        constexpr Jump absoluteJump{0xFF, 0x25};
        Expect(Get<std::uint8_t>(fixture.image, rowLookup - 1) == 0xA5
            && Get<std::uint8_t>(fixture.image, rowLookup + originalLookup.size()) == 0x5A
            && Get<std::uint8_t>(fixture.image, awardDispatch - 1) == 0xA5
            && Get<std::uint8_t>(fixture.image, awardDispatch + originalDispatch.size()) == 0x5A, description);
        if (active) {
            Expect(Get<Jump>(fixture.image, rowLookup) == absoluteJump
                && Get<Jump>(fixture.image, awardDispatch) == absoluteJump, description);
        } else {
            Expect(Get<LookupBytes>(fixture.image, rowLookup) == originalLookup
                && Get<DispatchBytes>(fixture.image, awardDispatch) == originalDispatch, description);
        }
    };

    const auto humanity = Get<int>(fixture.wallet, humanityOffset);
    const auto cache = Get<int>(fixture.wallet, discoveryCache);
    std::vector<std::uint8_t> backing(0x1000 + 0x30 + itemLotRows * (12 + itemLotRowSize));
    const Address manager = reinterpret_cast<Address>(backing.data());
    const Address lot = manager + 0x1000;
    const int lootRow = InstallParam(manager, 0x570, 0x600, lot, "ITEMLOT_PARAM_ST", itemLotRows, itemLotRowSize);
    Put(lot, 8, std::uint16_t{2});
    for (int index = 0; index < itemLotRows; ++index) {
        Put(lot, 0x30 + index * 12, 100 + index + index / 4);
    }
    const int penultimateId = 0x30 + (itemLotRows - 2) * 12;
    const int lastId = Get<int>(lot, penultimateId + 12);
    Put(lot, penultimateId + 12, Get<int>(lot, penultimateId));
    Put(lot, penultimateId, lastId);
    const auto setSlot = [&](int row, int slot, int itemId, int category,
        std::uint16_t weight, std::uint16_t cumulative, std::uint8_t quantity) {
        const int record = lootRow + row * itemLotRowSize;
        Put(lot, record + slot * 4, itemId);
        Put(lot, record + 0x20 + slot * 4, category);
        Put(lot, record + 0x40 + slot * 2, weight);
        Put(lot, record + 0x50 + slot * 2, cumulative);
        Put(lot, record + 0x8A + slot, quantity);
    };
    setSlot(0, 0, -1, -1, 80, 11, 0);
    setSlot(0, 1, 300, 0x40000000, 20, 13, 1);
    setSlot(1, 0, 301, 0x40000000, 74, 16, 1);
    setSlot(1, 1, 100'000, 0, 25, 0, 2);
    setSlot(1, 2, 301, 0x40000000, 1, 18, 3);
    for (int slot = 0; slot < 4; ++slot) {
        setSlot(2, slot, 400 + slot, 0x40000000, 25, 0, 1);
    }
    for (int row = 0; row < 3; ++row) {
        Put(lot, lootRow + row * itemLotRowSize + 0x80, -1);
    }
    Put(lot, lootRow + 3 * itemLotRowSize + 0x80, 23);
    Put(lot, lootRow + 3 * itemLotRowSize + 0x84, 55);
    Put(lot, lootRow + 3 * itemLotRowSize + 0x88, std::uint8_t{4});
    setSlot(3, 0, 500, 0x40000000, 0, 67, 1);
    setSlot(3, 1, 0, -1, 66, 23, 0);
    setSlot(4, 0, -1, -1, 90, 0, 0);

    const auto plan = BuildLootAwardPlan(std::span(backing).subspan(0x1000));
    Expect(plan.entries.size() == itemLotRows && plan.rows.size() >= 12 && plan.rows.back().sourceId == LootSidecarSeparator,
        "The award plan indexes every source row and terminates the last group");
    Expect(plan.entries.back().sourceId == lastId && plan.entries[itemLotRows - 2].sourceId == lastId - 1,
        "The award index sorts original IDs independently of physical row order");
    constexpr std::array<std::uint32_t, 5> firstVariant{0, 1, 4, 8, 11};
    for (std::size_t row = 0; row < firstVariant.size(); ++row) {
        Expect(plan.entries[row].sourceId == 100 + static_cast<int>(row) + (row == 4 ? 1 : 0)
            && plan.entries[row].firstRow == firstVariant[row],
            "Each lookup starts at its own source row's first award variant");
    }
    Expect(plan.rows[10].sourceId == LootSidecarSeparator, "A source ID gap terminates the prior award group");
    using LotRow = std::array<std::uint8_t, itemLotRowSize>;
    const auto verifyVariant = [&](int row, int slot, bool award, std::uint32_t temporaryFlag = 0) {
        auto expected = Get<LotRow>(lot, lootRow + row * itemLotRowSize);
        const Address record = reinterpret_cast<Address>(expected.data());
        for (int sibling = 0; sibling < 8; ++sibling) {
            if (sibling == slot) continue;
            Put(record, 0x40 + sibling * 2, std::uint16_t{});
            Put(record, 0x50 + sibling * 2, std::uint16_t{});
        }
        if (award) expected[0x92] |= static_cast<std::uint8_t>(1u << slot);
        if (temporaryFlag) Put(record, 0x60 + slot * 4, temporaryFlag);
        const int mixedRowOffset = row == 0 ? 1 : 0;
        const auto& actual = plan.rows[firstVariant[row] + slot - mixedRowOffset];
        Expect(actual.sourceId == plan.entries[row].sourceId && actual.data == expected,
            "Each variant preserves its source quantity, weight and native bookkeeping");
    };
    verifyVariant(0, 1, true);
    for (int slot = 0; slot < 3; ++slot) verifyVariant(1, slot, true);
    for (int slot = 0; slot < 4; ++slot) verifyVariant(2, slot, true, slot > 1 ? 0xE081'0001 : 0);
    verifyVariant(3, 0, true);
    verifyVariant(3, 1, false);
    Expect(plan.rows[11].data == Get<LotRow>(lot, lootRow + 4 * itemLotRowSize),
        "A source row with only an empty choice remains a native row");

    auto overflowTable = backing;
    const Address overflow = reinterpret_cast<Address>(overflowTable.data()) + 0x1000;
    for (int row = 0; row < 3; ++row) {
        Put(overflow, lootRow + row * itemLotRowSize + 0x80, 42);
    }
    bool overflowRejected = false;
    try {
        BuildLootAwardPlan(std::span(overflowTable).subspan(0x1000));
    } catch (const std::runtime_error&) {
        overflowRejected = true;
    }
    Expect(overflowRejected, "The planner rejects an overfull persistent event bucket");

    const auto stockLot = backing;
    const auto verifyDiscovery = [&](bool active, const char* description) {
        verifyPatch(active, description);
        verifyAwardCode(active, description);
        Expect(backing == stockLot, "Item Discovery and award-all leave the complete item-lot table unchanged");
    };
    const Address priorManager = Get<Address>(fixture.image, managerRva);
    Put(fixture.image, managerRva, manager);

    auto& session = *fixture.session;
    const auto owner = session.ReadState().player.value();
    session.SetFeature(feature, owner);
    verifyDiscovery(true, "Item Discovery enables the verified discovery changes and both award-all hooks");
    const float ratio = 2.1f + Get<float>(fixture.image, bonusOffset);
    const int displayedDiscovery = (static_cast<int>(ratio * 1000.0f) + 9) / 10;
    Expect(displayedDiscovery == 999999, "The game's displayed Item Discovery formula yields 999999");
    Expect(session.IsFeatureActive(feature), "Item Discovery records active state");
    const auto activeLookup = Get<LookupBytes>(fixture.image, rowLookup);
    const auto activeDispatch = Get<DispatchBytes>(fixture.image, awardDispatch);
    for (int attempt = 0; attempt < 2; ++attempt) {
        session.MaintainFeatures(session.ReadState());
        verifyDiscovery(true, "Repeated maintenance preserves the discovery and award-all changes");
        Expect(Get<LookupBytes>(fixture.image, rowLookup) == activeLookup
            && Get<DispatchBytes>(fixture.image, awardDispatch) == activeDispatch,
            "Repeated maintenance does not reinstall the award-all hooks");
    }
    Expect(Get<int>(fixture.wallet, humanityOffset) == humanity && Get<int>(fixture.wallet, discoveryCache) == cache,
        "Item Discovery leaves the character's humanity and stat cache untouched");
    session.SetFeature(feature, owner, 0, false);
    verifyDiscovery(false, "Disabling Item Discovery restores the complete original instructions and bonus");
    Expect(!session.IsFeatureActive(feature), "Disabling Item Discovery clears active state");

    constexpr Jump foreign{0xEB, 0x76};
    Put(fixture.image, branches[1].rva, foreign);
    bool rejected = false;
    try {
        session.SetFeature(feature, owner);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Expect(rejected && !session.IsFeatureActive(feature) && Get<Jump>(fixture.image, branches[0].rva) == branches[0].original
        && Get<Jump>(fixture.image, branches[1].rva) == foreign && Get<std::uint32_t>(fixture.image, bonusOffset) == originalBonus,
        "A mismatching second instruction prevents either patch from being applied");
    verifyAwardCode(false, "A mismatching discovery branch prevents installation of either award-all hook");
    Put(fixture.image, branches[1].rva, branches[1].original);

    constexpr float foreignBonus = 3.0f;
    Put(fixture.image, bonusOffset, foreignBonus);
    rejected = false;
    try {
        session.SetFeature(feature, owner);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Expect(rejected && !session.IsFeatureActive(feature) && Get<float>(fixture.image, bonusOffset) == foreignBonus,
        "A mismatching bonus is preserved and prevents enabling Item Discovery");
    verifyBranches(false, "A mismatching bonus prevents both branch changes");
    verifyAwardCode(false, "A mismatching bonus prevents installation of either award-all hook");
    Put(fixture.image, bonusOffset, originalBonus);

    auto foreignDispatch = originalDispatch;
    foreignDispatch.front() ^= 1;
    Put(fixture.image, awardDispatch, foreignDispatch);
    rejected = false;
    try {
        session.SetFeature(feature, owner);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Expect(rejected && !session.IsFeatureActive(feature)
        && Get<LookupBytes>(fixture.image, rowLookup) == originalLookup
        && Get<DispatchBytes>(fixture.image, awardDispatch) == foreignDispatch && backing == stockLot,
        "A mismatching award dispatcher prevents both hooks and preserves the foreign bytes and the item-lot table");
    verifyPatch(false, "A mismatching award dispatcher prevents the discovery changes");
    Put(fixture.image, awardDispatch, originalDispatch);

    session.SetFeature(feature, owner);
    Put(fixture.camera, Build::FollowCameraTarget, Address{});
    session.MaintainFeatures(session.ReadState());
    verifyDiscovery(false, "Returning to the offline title restores discovery and award-all instructions and bonus");
    Expect(session.IsFeatureActive(feature), "The offline title retains the original owner's feature selection");
    Put(fixture.camera, Build::FollowCameraTarget, fixture.player);
    session.MaintainFeatures(session.ReadState());
    verifyDiscovery(true, "Returning to the original offline owner reapplies discovery and award-all");

    Put(fixture.options, Build::LaunchSetting, std::uint8_t{1});
    session.MaintainFeatures(session.ReadState());
    verifyDiscovery(false, "Going online restores discovery and award-all instructions and bonus");
    Expect(!session.IsFeatureActive(feature), "Going online clears active Item Discovery");
    rejected = false;
    try {
        session.SetFeature(feature, owner);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Expect(rejected && !session.IsFeatureActive(feature), "Online session rejects enabling Item Discovery");
    verifyDiscovery(false, "An online enable attempt preserves the original instructions and bonus");
    Put(fixture.options, Build::LaunchSetting, std::uint8_t{0});

    session.SetFeature(feature, owner);
    Put(fixture.image, Build::LoginManager, Address{});
    session.MaintainFeatures(session.ReadState());
    verifyDiscovery(false, "Loss of offline proof restores discovery and award-all instructions and bonus");
    Expect(!session.IsFeatureActive(feature) && session.IsFeatureSuspended(feature),
        "Temporary loss of offline proof suspends Item Discovery");
    Put(fixture.image, Build::LoginManager, fixture.login);
    session.MaintainFeatures(session.ReadState());
    verifyDiscovery(true, "Item Discovery resumes after offline validation");

    Put(fixture.data, Build::PlayerData, fixture.anotherWallet);
    session.MaintainFeatures(session.ReadState());
    verifyDiscovery(true, "Changing the offline owner rebinds the selected Item Discovery feature");
    Expect(session.IsFeatureActive(feature) && !session.IsFeatureSuspended(feature),
        "Item Discovery stays selected across a ready offline owner change");
    session.DisableFeatures();
    verifyDiscovery(false, "Disabling the rebound feature restores discovery and award-all instructions and bonus");
    Put(fixture.data, Build::PlayerData, fixture.wallet);
    Put(fixture.image, managerRva, priorManager);
}

void VerifyEquipmentWeight(const SessionFixture& fixture) {
    constexpr int managerRva = 0x1C7E000;
    std::vector<std::uint8_t> backing(0x7D000);
    const Address manager = reinterpret_cast<Address>(backing.data());
    const Address weapon = manager + 0x1000;
    const Address armor = manager + 0x59000;
    const Address ring = manager + 0x70000;
    const std::array cells{
        weapon + InstallParam(manager, 0x18, 0x680, weapon, "EQUIP_PARAM_WEAPON_ST", 1245, 0x110) + 0xC,
        armor + InstallParam(manager, 0x60, 0x700, armor, "EQUIP_PARAM_PROTECTOR_ST", 324, 0xE8) + 0x20,
        ring + InstallParam(manager, 0xA8, 0x780, ring, "EQUIP_PARAM_ACCESSORY_ST", 41, 0x40) + 0x8,
    };
    for (const Address cell : cells) {
        Put(cell, 0, 3.5f);
    }
    Put(fixture.image, managerRva, manager);

    auto& session = *fixture.session;
    const auto owner = session.ReadState().player.value();
    session.SetFeature(TrainerFeature::ZeroWeight, owner);
    for (const Address cell : cells) {
        Expect(Get<float>(cell, 0) == 0.0f, "Equipment weight is cleared");
    }

    session.DisableFeatures();
    for (const Address cell : cells) {
        Expect(Get<float>(cell, 0) == 3.5f, "Equipment weight restores");
    }

    session.SetFeature(TrainerFeature::ZeroWeight, owner);
    Put(fixture.image, Build::NetworkManager, Address{});
    session.MaintainFeatures(session.ReadState());
    Expect(!session.HasActiveFeatures() && session.IsFeatureSuspended(TrainerFeature::ZeroWeight),
        "An unreadable network state suspends the zero-weight request");
    for (const Address cell : cells) {
        Expect(Get<float>(cell, 0) == 3.5f, "Loss of offline proof restores each equipment bank");
    }
    Put(fixture.image, Build::NetworkManager, fixture.network);
    session.MaintainFeatures(session.ReadState());
    for (const Address cell : cells) {
        Expect(Get<float>(cell, 0) == 0.0f, "A valid offline character resumes zero weight");
    }
    session.DisableFeatures();
    Put(fixture.image, managerRva, Address{});
}

void VerifyDurability(const SessionFixture& fixture) {
    constexpr int indices = 0x2A4;
    constexpr int equippedIds = 0x324;
    constexpr int inventory = 0x3A0;
    constexpr int durability = 0x14;
    std::array<std::uint8_t, 0x1C> backing{};
    const Address record = reinterpret_cast<Address>(backing.data());
    const Address wallet = fixture.wallet;
    for (int slot = 0; slot < 12; ++slot) {
        Put(wallet, indices + slot * 4, -1);
        Put(wallet, equippedIds + slot * 4, -1);
    }
    Put(wallet, indices, 0);
    Put(wallet, equippedIds, 100000);
    Put(wallet, inventory + 0x20, 1);
    Put(wallet, inventory + 0x60, 0);
    Put(wallet, inventory + 0x30, record);
    Put(wallet, inventory + 0x38, Address{});
    Put(record, 0, 0);
    Put(record, 4, 100000);
    Put(record, durability, 200);

    auto& session = *fixture.session;
    const auto owner = session.ReadState().player.value();
    session.SetFeature(TrainerFeature::InfiniteDurability, owner);
    Put(record, durability, 180);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<int>(record, durability) == 200, "Equipped-item wear restores");

    Put(record, durability, 240);
    session.MaintainFeatures(session.ReadState());
    Put(record, durability, 239);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<int>(record, durability) == 240, "A repair becomes the new durability baseline");

    Put(wallet, equippedIds, 101000);
    Put(record, 4, 101000);
    Put(record, durability, 100);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<int>(record, durability) == 100, "A replacement in the same record uses its own baseline");
    Put(record, durability, 99);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<int>(record, durability) == 100, "Replacement item wear restores");

    session.SetFeature(TrainerFeature::InfiniteDurability, owner, 0, false);
    Put(record, durability, 98);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<int>(record, durability) == 98, "Durability wear resumes when disabled");

    session.SetFeature(TrainerFeature::InfiniteDurability, owner);
    Put(record, durability, 160);
    session.MaintainFeatures(session.ReadState());
    Put(fixture.login, Build::LoggedIn, std::uint8_t{1});
    Put(record, durability, 159);
    session.MaintainFeatures(session.ReadState());
    Expect(!session.HasActiveFeatures() && Get<int>(record, durability) == 159,
        "Going online stops durability maintenance and preserves native repair and wear");
    Put(fixture.login, Build::LoggedIn, std::uint8_t{0});
    Put(record, durability, 158);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<int>(record, durability) == 158, "Returning offline does not resume durability protection");

    session.SetFeature(TrainerFeature::InfiniteDurability, owner);
    Put(record, durability, 157);
    session.MaintainFeatures(session.ReadState());
    Expect(Get<int>(record, durability) == 158, "Manually re-enabling durability captures a fresh baseline");
    session.SetFeature(TrainerFeature::InfiniteDurability, owner, 0, false);
    Put(wallet, inventory + 0x30, Address{});
}

}  // namespace
}  // namespace dsr::checks

void RunFeatureChecks(const dsr::SessionFixture& fixture) {
    dsr::checks::VerifyMovementSpeed(fixture);
    dsr::checks::VerifyOfflineProofRollback(fixture);
    dsr::checks::VerifyReloadContinuity(fixture);
    dsr::checks::VerifyStatusAndOneHit(fixture);
    dsr::checks::VerifyMaxItemDiscovery(fixture);
    dsr::checks::VerifyEquipmentWeight(fixture);
    dsr::checks::VerifyDurability(fixture);
}
