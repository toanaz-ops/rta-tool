// SPDX-License-Identifier: AGPL-3.0-or-later
// Part of RTA Tool -- app/src/measure. JUCE (juce::Thread only). See
// docs/plans/2026-08-27-audioio-rta-impl-plan.md §3.4, §6 Wave D, §9 traps
// T-1 / T-3 / T-4 / T-5.
#pragma once

#include "measure/AnalysisPublish.h"
#include "measure/Analyser.h"
#include "measure/AnalyserRebuild.h"
#include "measure/AnalysisThreadSplState.h"
#include "measure/AtomicSharedPtr.h"
#include "measure/AverageGroup.h"
#include "measure/RawCaptureBuffer.h"
#include "measure/RoutingPlan.h"
#include "measure/Snapshot.h"
#include "measure/SnapshotSource.h"

#include "rta/platform/CaptureBus.h"
#include "rta/platform/Fault.h"

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace rta::measure {

/// L7-DELAY task F2's raw-capture handoff (docs/plans/2026-09-07-L7-delay-
/// impl-plan.md; record docs/dsp/2026-09-06-l7-auto-delay.md sec.11.2): two
/// spans of exactly the requested length, published once
/// `AnalysisThread::armLocateCapture`'s accumulator fills. Owned by whoever
/// reads `AnalysisThread::locateCapture()` -- a plain copy, not a view into
/// the thread's own scratch, so it stays valid after the thread moves on.
struct LocateCapture {
    std::vector<float> reference;
    std::vector<float> measurement;
};

// `kMaxTransferFunctions` -- the compile-time cap on live transfer functions --
// now lives in RoutingPlan.h (included above), because it is a routing fact the
// publish-membership sync in AnalysisPublish must also honour and that file
// cannot include this one. See its comment there for the memory arithmetic.

/// The thin, JUCE-owning wrapper plan §1.3 promises around the pure
/// `Analyser` body: drains a live `rta::platform::CaptureBus` (fed by a real
/// `rta::platform::AudioIo` device callback, or by `SyntheticInput` through
/// the same `pushFromCallback` entry point -- this class does not care
/// which) and publishes at a bounded rate.
///
/// Owns no device of its own and outlives no bus: the CALLER (eventually
/// `MainComponent`, trap T-1) must declare the `AudioIo` it reads from
/// before this member and destroy this member before that one, since this
/// thread keeps reading `bus_` until `stopThread()` returns.
class AnalysisThread final : public juce::Thread, public SnapshotSource {
public:
    /// `config` is a template: fftSize, hopSize, fraction, frequency range,
    /// window and averaging are fixed for the life of this thread.
    /// `config.sampleRate` is only the STARTING rate -- every time
    /// `bus.epoch()` changes (a device open or reconfiguration; see
    /// `CaptureBus::prepare`), the internal `Analyser` is rebuilt at
    /// `bus.sampleRate()` instead, and the fresh `Analyser` (no buffered
    /// samples, no running average) is itself the drain on this side of the
    /// bus; the rings are drained on this thread (`serviceResyncAsConsumer`),
    /// never by `prepare()`, since only the consumer may write a read index.
    ///
    /// Starts the thread immediately; there is no separate `start()`.
    AnalysisThread(rta::platform::CaptureBus& bus, const Analyser::Config& config);

    /// Trap T-1: `stopThreadNoKill` (ThreadStop.h) here, in this class's OWN destructor --
    /// not only relying on the owner's member-declaration order. A thread
    /// still inside `run()` when `bus_` (owned by a sibling member) is
    /// destroyed out from under it is a crash that happens only at
    /// shutdown, on a customer's machine, once.
    ~AnalysisThread() override;

    AnalysisThread(const AnalysisThread&) = delete;
    AnalysisThread& operator=(const AnalysisThread&) = delete;

    /// Safe from any thread (trap T-5: writer = this thread, reader = the
    /// message thread, nothing else).
    [[nodiscard]] SnapshotPtr latest() const override;

    /// station-3 STORE task T1, corrected fix round 1 (MEDIUM F2):
    /// `baseConfig_` is NOT immutable for the life of this thread --
    /// `applyPendingReferenceDelay()` (below, called from `run()` on THIS
    /// thread) writes `baseConfig_.referenceDelaySamples` live, on the
    /// operator's APPLY button. Returning a reference to it would hand the
    /// message thread a pointer into state the analysis thread can mutate
    /// out from under it. Returns a BY-VALUE copy of only the four fields
    /// that really are written exactly once, at construction, and never
    /// again -- see `measure::CaptureConfig`'s own comment for the full
    /// enumeration of `baseConfig_`'s writers this claim rests on. Exists so
    /// a caller freezing a live measurement
    /// (`CaptureConverter::traceFromSnapshot`) can read window/averaging
    /// straight off the analyser that produced the data, rather than a
    /// throwaway `Analyser::Config{}` that silently goes stale the day a
    /// runtime control changes one of these fields.
    [[nodiscard]] CaptureConfig captureConfig() const noexcept {
        return CaptureConfig{baseConfig_.window, baseConfig_.averaging, baseConfig_.transferAveraging,
                             baseConfig_.transferFifoDepth};
    }

    /// The last exception `run()` caught, or `Fault::Kind::None`. Mirrors
    /// `AudioIo::lastFault()`'s mutex-guarded shape (trap T-8: a
    /// `std::string`, never a `juce::String`, crosses this boundary).
    [[nodiscard]] rta::platform::Fault lastFault() const;

    /// How many paired hops the route currently at position `routeIndex` of
    /// the live `RoutingPlan` has been fed, or 0 for an out-of-range index.
    ///
    /// Deliberately keyed by ROUTE POSITION (ascending measurement channel,
    /// the same order `planRouting` returns), not by `TransferRoute::tfIndex`
    /// directly: `tfIndex` is the GROUPING tag two routes share on purpose
    /// when they name the same reference channel (record §6), so using it as
    /// the `analysers_` slot would make two same-reference routes collide on
    /// one Analyser instead of getting one each -- exactly the "N Analysers"
    /// property this task exists to provide. Position in `plan.routes` is
    /// always distinct per measurement channel, which is what `analysers_`
    /// is actually indexed by (see `drainPaired`'s own comment).
    ///
    /// An atomic this class owns (task B2/T11), NOT `Analyser::framesAnalysed()`,
    /// a plain counter only this thread may touch. Safe from any thread.
    [[nodiscard]] std::uint64_t routeHopCount(int routeIndex) const noexcept;

    /// L7-DELAY task F2 (record sec.11.2). Arms the raw-capture accumulator
    /// for route `routeIndex` at `length` samples -- message-thread call,
    /// picked up on the NEXT `drain()`, never inside the audio callback (the
    /// accumulator lives entirely on this thread; see RawCaptureBuffer.h).
    /// Overwrites any capture already in progress or already published and
    /// not yet read: a second Locate before the first is consumed simply
    /// restarts it, no queue -- this thread runs exactly one Locate at a
    /// time, the same one-shot shape MainComponentDelay.cpp's caller relies
    /// on.
    void armLocateCapture(int routeIndex, std::size_t length) noexcept;

    /// The most recently COMPLETED capture, or nullptr before the first one
    /// finishes filling (or right after a fresh `armLocateCapture` clears
    /// the previous result). Safe from any thread -- same atomic-pointer-
    /// swap shape as `latest()`. The caller (`MainComponent`) is expected to
    /// compare the returned pointer's identity against the last one it
    /// handled, since this always reports the latest capture, published
    /// exactly once per Locate.
    [[nodiscard]] std::shared_ptr<const LocateCapture> locateCapture() const noexcept;

    /// L7-DELAY task F2 (record sec.1.6, sec.8): an Apply is an explicit
    /// engine rebuild, never a live nudge -- picked up on the next
    /// `drain()`, rebuilding every `Analyser` (same "every position
    /// together" rule `rebuildAnalysersIfEpochChanged` already follows) with
    /// `Config::referenceDelaySamples = delaySamples`. Per-route delay
    /// compensation and its persistence are explicitly deferred by the plan
    /// (record sec.13: "already a [tf] field in L6b schema 3") -- this
    /// session-only, whole-`baseConfig_` form is exactly that plan's scope,
    /// not a shortcut past it.
    void applyReferenceDelay(int delaySamples) noexcept;

    /// The `referenceDelaySamples` the live `Analyser`s were LAST rebuilt
    /// with -- 0 until the first `applyReferenceDelay`. Safe from any
    /// thread; what a caller polls to confirm an Apply has taken effect.
    [[nodiscard]] int appliedReferenceDelaySamples() const noexcept;

    // --- Lane L6a task W0-D: the SPL feed ---------------------------------

    /// How many per-metric window spans `publishIfDue` has room for.
    ///
    /// DECLARED FROM `SplConfig::kMaxMetrics`, not repeated as 16 (PR #17
    /// verifier defect 1). Two independent numbers is how the hole opened:
    /// `SplConfig::metrics` was unbounded, this array was fixed, and a config
    /// one metric past the bound made `fillMetricWindows` give up and the
    /// publish path fall back to a single shared window -- a C-weighted metric
    /// published A-weighted numbers under a C label. `SplSession::start` now
    /// truncates the metric list to the SAME constant, so the array cannot be
    /// too small for the list it is filled from, and raising the cap is one
    /// edit in `SplConfig`.
    static constexpr std::size_t kMaxSplMetricWindows = SplConfig::kMaxMetrics;

    /// Starts SPL logging on `channels` -- message-thread call, picked up on
    /// the NEXT `drain()`, never inside the audio callback. Replaces any
    /// session already running and zeroes the published counters.
    ///
    /// The channel list is NOT bounded by `kMaxTransferFunctions`: the SPL
    /// meters are their own array, sized by logged channels, and a route past
    /// that cap must still log (W0-D D1b).
    ///
    /// `logDirectory` is W2-E2a's own addition: empty (the default) means
    /// state only -- `SplChannelState` (history/alarms/dose/Ln) runs but
    /// nothing touches disk, which is what every existing caller of this
    /// method (app/tests_juce/test_spl_drain.cpp) asked for before this task
    /// and keeps asking for unchanged. Non-empty starts the log-writing
    /// pipeline (`SplLogPipeline`) against that directory: one file per
    /// logged channel plus a session header (record §10), opened fresh every
    /// time this is called with `enable == true`, never appended to.
    /// `calibratorLevelDb`: threaded to `SplLogHeaderInfo::calibratorLevelDb`,
    /// absent for an uncalibrated start (task W2-E2b part A).
    void enableSplLogging(const SplConfig& config, std::span<const int> channels,
                          std::string logDirectory = {},
                          std::optional<double> calibratorLevelDb = std::nullopt);

    /// Stops it, picked up the same way. Also stops the log pipeline (if one
    /// was started) -- drains whatever is already queued, then joins its
    /// writer thread.
    void disableSplLogging();

    /// Blocks completed on `channel` since the session started, or 0.
    /// Safe from any thread, same reason `routeHopCount` is.
    [[nodiscard]] std::uint64_t splBlockCount(int channel) const noexcept;

    /// The OR of every `rta::meter::BlockFlag` any block on `channel` has
    /// carried. MONOTONIC on purpose: a later clean block must not erase the
    /// fact that a `Gap` happened, because the log is the evidence.
    [[nodiscard]] std::uint32_t splFlagsSeen(int channel) const noexcept;

    /// Samples the bus lost across every block on `channel`. Elapsed samples
    /// is `Sigma(blockSamples + droppedSamples)` (SPL-R1, SPL-R2).
    [[nodiscard]] std::uint64_t splDroppedSamples(int channel) const noexcept;

    /// W2-E2a: blocks the log pipeline could not queue for `channel` because
    /// its fixed-capacity ring was full -- the writer thread (disk I/O)
    /// falling behind the analysis thread, never the producer waiting for
    /// room (`SplLogPipeline`'s own class comment). Safe from any thread,
    /// same reason `splDroppedSamples` is. 0 when nothing is logging to disk.
    [[nodiscard]] std::uint64_t splLogDroppedBlocks(int channel) const noexcept;

    /// Station-4 fix round (PR #31, verifier finding 6): the same mirror
    /// shape as `splLogDroppedBlocks` above, over
    /// `splState_.logPipeline.writeFailed(channel)`.
    [[nodiscard]] bool splLogWriteFailed(int channel) const noexcept;

    /// LOW follow-up batch, item 9: a direct, race-free mirror of
    /// `splState_.logPipeline.enabled()` -- `SplLogPipeline::disable()`
    /// clears its own `running_` flag as the very FIRST thing it does,
    /// before the join that follows (SplLogPipeline.cpp's own comment on
    /// `disable()`), so this flipping to `false` is a direct observation of
    /// "the disable path actually called `SplLogPipeline::disable()`" with
    /// no dependency on how fast the writer thread's own drain runs.
    /// `test_spl_log_wiring_disable.cpp` uses this to catch a disable path
    /// that skips the call, which a burst-then-read-the-files timing test
    /// cannot reliably do. Safe from any thread, same reason
    /// `splLogWriteFailed` is.
    ///
    /// `ForTest` suffix (LOW V4): no production caller reads this -- production
    /// decides its SPL-logging state from `SplLoggingDecision.h`'s own inputs.
    /// Every real caller is a test, which is what tools/orphan_check.py's
    /// TEST HOOK rule exists to name.
    [[nodiscard]] bool isSplLoggingEnabledForTest() const noexcept;

    /// Makes the next `runBody()` tick throw, so a test can drive `run()`'s
    /// catch, `lastFault()` and its readers without a real bad_alloc.
    void throwOnNextTickForTest() noexcept { throwNextTick_.store(true, std::memory_order_release); }
    /// The next `count` Analyser builds throw std::bad_alloc (rebuild-fault test).
    void failRebuildsForTest(int count) noexcept { failRebuildsForTest_.store(count); }

    /// The bus's resync state (CaptureBus.h): a capture armed before a change
    /// of `resyncSequence()` is shifted by the resync and must be abandoned.
    [[nodiscard]] std::uint64_t resyncSequence() const noexcept { return bus_.resyncSequence(); }
    [[nodiscard]] bool resyncPending() const noexcept { return bus_.resyncPending(); }
    /// Frames the bus refused (ring full) on any channel since it was built. A raw
    /// capture armed before a rise of this lost samples from its timeline.
    [[nodiscard]] std::uint64_t droppedFrames() const noexcept { return bus_.totalDrops(); }

    /// Message-thread call: END check's drift > cl. 5.2's 0.5 dB, cleared by
    /// a fresh `enableSplLogging` -- read by `fillSplPublishInput` (§15 A2).
    void setCalibrationInvalid(int channel, bool invalid) noexcept;
    [[nodiscard]] bool calibrationInvalid(int channel) const noexcept;

private:
    /// Trap T-3: `SpectrumEngine::process` (reached through
    /// `Analyser::pushMeasurement` / `pushReference`) can throw. An
    /// exception escaping `juce::Thread::run()` terminates the process --
    /// during a show. This override is the whole of the catch; the real
    /// loop is `runBody()`.
    void run() override;
    void runBody();

    void rebuildAnalysersIfEpochChanged();
    void startRebuild();
    void stepRebuild();
    void applyPendingReferenceDelay();
    void drain();
    /// Peeks `refChannel`'s ring and every route in `plan.routes` naming it
    /// as `referenceChannel`, discarding NOTHING until every one of those
    /// peeks has succeeded for the hop about to be consumed (PairedDrain.h's
    /// precedent, one level up: a short read on any ring in the group after
    /// an earlier one was already discarded would misalign that whole
    /// group). Two routes sharing `refChannel` are therefore always driven
    /// the SAME number of hops in the same call (R6's "identical reference
    /// hops" case); a route naming a DIFFERENT reference channel is driven
    /// by a separate call to this function, with its own independently
    /// computed hop count (R6's "independent counters" case) -- the grouping
    /// is what makes the two halves of T11 both true from the same drain.
    void drainPaired(int refChannel, const RoutingPlan& plan);
    void drainRole(rta::platform::ChannelRole role, bool isReference);
    /// Fable review D3: drains (and SPL-feeds) every channel the callback
    /// writes -- role other than Unused -- that no analyser consumes: an
    /// unpaired MEAS/REF, or a second MEAS/REF on the plain RTA path. Left
    /// alone its ring fills in ~1.4 s and every refused block raises
    /// `totalDrops()`, which SWEEP/LOCATE read as "the machine is too slow".
    void drainOrphans(const RoutingPlan& plan);
    /// W0-D: feeds `channel`'s ALREADY-PEEKED scratch to the SPL session and
    /// republishes that channel's counters. Never a second read of the ring
    /// (record §0 hazard 2: `rta::dsp::RingBuffer` has one `readIndex_` and
    /// `drainPaired` owns it).
    void feedSpl(int channel);
    void applyPendingSplRequest();
    /// W0-D: fills `input` from the live session, writing metric `i`'s own
    /// window into `metricWindows[i]`. `input.config` stays nullptr -- the one
    /// way to say "nothing is logging" -- when there is no session or the
    /// first block has not closed. The caller owns `metricWindows` so nothing
    /// here allocates during a publish.
    void fillSplPublishInput(SplPublishInput& input,
                             std::span<std::span<const rta::meter::Block>> metricWindows) const;
    void publishIfDue();
    void recordFault(rta::platform::Fault::Kind kind, const std::string& message);

    rta::platform::CaptureBus& bus_;
    Analyser::Config baseConfig_;
    /// Built once at `kMaxTransferFunctions`, never resized (see that constant).
    /// `analysers_[0]` also serves the plain single-channel RTA path when no
    /// route exists. A slot may only be fed or published while
    /// `rebuild_.isFresh(slot)` -- see AnalyserRebuild.h.
    std::vector<std::unique_ptr<Analyser>> analysers_;
    AnalyserRebuild rebuild_{static_cast<std::size_t>(kMaxTransferFunctions)};
    bool rebuildFaultRecorded_ = false;  // one fault per sweep, not one per retry
    std::atomic<int> failRebuildsForTest_{0};
    std::uint64_t lastEpoch_ = 0;

    /// One hop of scratch PER CHANNEL, allocated once, indexed by channel number.
    std::array<std::vector<float>, static_cast<std::size_t>(rta::platform::kMaxChannels)>
        channelScratch_;

    /// Paired-hop count per transfer function, read back by `routeHopCount`.
    std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(kMaxTransferFunctions)>
        routeHopCounts_{};

    /// AtomicSharedPtr rather than a bare std::atomic over the shared_ptr --
    /// see measure/AtomicSharedPtr.h for why the C++20 specialisation cannot
    /// be named directly. The publish is still one pointer swap, and it adds
    /// no lock of OURS on MSVC/libstdc++; on Apple libc++ the fallback is
    /// lock-based inside the standard library (measured: not lock-free on
    /// either path -- see that header). Safe either way because no load or
    /// store here is reachable from the audio callback: writer is this
    /// thread, reader is the message thread.
    AtomicSharedPtr<const Snapshot> latest_;
    std::uint32_t lastPublishMs_ = 0;

    /// Task F2 (record §6): the one live group this thread publishes.
    /// Written and read from this thread ALONE (`publishIfDue`'s own call to
    /// `syncAverageGroupMembership`/`publishAverageGroup`, both in
    /// AnalysisPublish.h) -- there is no cross-thread accessor, so no lock
    /// is needed the way `faultLock_` below needs one for a value the
    /// message thread also reads.
    AverageGroup averageGroup_;
    /// `syncAverageGroupMembership`'s own memory of what it last built
    /// `averageGroup_` from -- see that function's header comment.
    std::vector<int> lastGroupTfIndices_;

    mutable std::mutex faultLock_;
    rta::platform::Fault fault_;

    // --- L7-DELAY task F2: raw-capture handoff and Apply ------------------
    // This thread's OWN accumulator, never the callback's (RawCaptureBuffer.h).
    RawCaptureBuffer locateBuffer_;
    int locateRouteIndex_ = -1;     // analysis-thread-local once armed
    bool locateCapturing_ = false;  // ditto
    std::atomic<int> requestedRouteIndex_{-1};
    std::atomic<std::size_t> requestedCaptureLength_{0};
    std::atomic<bool> locateArmRequested_{false};
    std::atomic<bool> throwNextTick_{false};  // throwOnNextTickForTest
    /// Same substitution, same reason (measure/AtomicSharedPtr.h): this one
    /// is written by the analysis thread when a Locate capture fills and read
    /// by the message thread that polls `locateCapture()`.
    AtomicSharedPtr<const LocateCapture> locateCapture_;

    std::atomic<int> pendingReferenceDelay_{0};
    std::atomic<bool> applyDelayRequested_{false};
    std::atomic<int> appliedReferenceDelay_{0};

    // --- Lane L6a: the SPL feed (tasks W0-D, W2-E1, W2-E2a) ---------------
    // Factored into its own JUCE-free struct (LOW follow-up batch, item 16)
    // so this class's own header stays clear of the 400-line hard cap -- see
    // AnalysisThreadSplState.h for the full field-by-field rationale and
    // AnalysisThreadSpl.cpp for the one translation unit that reads and
    // writes every field of it.
    AnalysisThreadSplState splState_;
};

// Fix round 1, MEDIUM F2: structural proof, not just a runtime test, that a
// later edit cannot silently turn `captureConfig()` back into a reference
// into the live, analysis-thread-mutable `baseConfig_` -- the exact defect
// this whole struct exists to close. A reference return type here would
// fail this at COMPILE time, before any test binary even runs.
static_assert(!std::is_reference_v<decltype(std::declval<const AnalysisThread&>().captureConfig())>,
             "AnalysisThread::captureConfig() must return CaptureConfig BY VALUE -- "
             "never a reference into baseConfig_, which applyPendingReferenceDelay() "
             "(the analysis thread) mutates live (fix round 1 MEDIUM F2)");

}  // namespace rta::measure
