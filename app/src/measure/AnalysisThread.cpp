// SPDX-License-Identifier: AGPL-3.0-or-later
// Part of RTA Tool -- app/src/measure. JUCE (juce::Thread only). See
// docs/plans/2026-08-27-audioio-rta-impl-plan.md §3.4, §6 Wave D;
// docs/plans/2026-09-06-L6b-impl-plan.md task B2 (record §6).
#include "measure/AnalysisThread.h"

#include "measure/PairedDrain.h"
#include "measure/ThreadStop.h"

#include <algorithm>
#include <utility>

namespace rta::measure {

namespace {

// Plan §1.4: analysis publish rate is at most 20 Hz. A view repainting
// faster than the eye resolves costs CPU during a show and buys nothing.
constexpr std::uint32_t kMinPublishIntervalMs = 50;

}  // namespace

// THE WINDOW ARRAY'S BOUND IS A GATE, NOT A CONVENTION (round-2 verifier) --
// the static_assert itself, beside `kMaxSplMetricWindows`'s own declaration,
// lives in AnalysisThreadSpl.cpp now (moved there under this file's 400-line
// cap by lane L6a task W2-E1; the SPL half is that file's whole subject).

AnalysisThread::AnalysisThread(rta::platform::CaptureBus& bus, const Analyser::Config& config)
    : juce::Thread("rta AnalysisThread")
    , bus_(bus)
    , baseConfig_(config) {
    // Built once, at kMaxTransferFunctions, and never resized -- see that
    // constant's own header comment. Every entry shares baseConfig_ today;
    // a per-position Config (its own delay, its own trim) is B3/B4's job.
    analysers_.reserve(static_cast<std::size_t>(kMaxTransferFunctions));
    for (int i = 0; i < kMaxTransferFunctions; ++i) {
        analysers_.push_back(std::make_unique<Analyser>(config));
    }
    for (auto& scratch : channelScratch_) {
        scratch.assign(config.hopSize, 0.0f);
    }
    // The set above was built from `config`. When the bus was already prepared
    // at that very rate there is nothing for the first tick's epoch check to
    // rebuild: skipping it avoids a second, identical ~110 ms build (and, with
    // the one-slot-per-tick sweep, ~100-200 ms during which the first hops would
    // be consumed unanalysed). Epoch is read BEFORE the rate, so a prepare()
    // landing between the two reads leaves the epoch behind and still rebuilds.
    const std::uint64_t epochAtStart = bus_.epoch();
    const double busRate = bus_.sampleRate();
    if (busRate <= 0.0 || busRate == config.sampleRate) {
        lastEpoch_ = epochAtStart;
    }
    // Attached before the thread starts: from here a prepare() raises the
    // producer gate and this thread lowers it (CaptureBus.h, "Resync").
    bus_.attachConsumer();
    startThread();
}

AnalysisThread::~AnalysisThread() {
    // Trap T-1: belt and braces even though the owner's member-declaration
    // order also guarantees this thread stops before bus_ is torn down.
    // Never force-killed: see ThreadStop.h for why, and for the bound that
    // makes an unbounded join safe.
    stopThreadNoKill(*this);
    bus_.detachConsumer();
}

SnapshotPtr AnalysisThread::latest() const {
    return latest_.load(std::memory_order_acquire);
}

rta::platform::Fault AnalysisThread::lastFault() const {
    const std::lock_guard<std::mutex> lock(faultLock_);
    return fault_;
}

std::uint64_t AnalysisThread::routeHopCount(int routeIndex) const noexcept {
    if (routeIndex < 0 || routeIndex >= kMaxTransferFunctions) {
        return 0;
    }
    return routeHopCounts_[static_cast<std::size_t>(routeIndex)].load(std::memory_order_relaxed);
}

void AnalysisThread::armLocateCapture(int routeIndex, std::size_t length) noexcept {
    requestedRouteIndex_.store(routeIndex, std::memory_order_relaxed);
    requestedCaptureLength_.store(length, std::memory_order_relaxed);
    // Clear any stale result BEFORE the request is visible, so a caller that
    // polls locateCapture() right after this call never mistakes the
    // PREVIOUS Locate's answer for the one just armed.
    locateCapture_.store(nullptr, std::memory_order_relaxed);
    locateArmRequested_.store(true, std::memory_order_release);
}

std::shared_ptr<const LocateCapture> AnalysisThread::locateCapture() const noexcept {
    return locateCapture_.load(std::memory_order_acquire);
}

void AnalysisThread::applyReferenceDelay(int delaySamples) noexcept {
    pendingReferenceDelay_.store(delaySamples, std::memory_order_relaxed);
    applyDelayRequested_.store(true, std::memory_order_release);
}

int AnalysisThread::appliedReferenceDelaySamples() const noexcept {
    return appliedReferenceDelay_.load(std::memory_order_acquire);
}

void AnalysisThread::recordFault(rta::platform::Fault::Kind kind, const std::string& message) {
    const std::lock_guard<std::mutex> lock(faultLock_);
    fault_.kind = kind;
    fault_.message = message;
    ++fault_.sequence;
}

void AnalysisThread::applyPendingReferenceDelay() {
    if (!applyDelayRequested_.exchange(false, std::memory_order_acquire)) {
        return;
    }
    baseConfig_.referenceDelaySamples = pendingReferenceDelay_.load(std::memory_order_relaxed);

    // An Apply is an engine rebuild (record sec.1.6/sec.8 -- the coherence
    // gate re-fill that follows, ~16 frames of nullopt, is the accepted cost,
    // not a defect). It now proceeds one Analyser per tick (AnalyserRebuild.h);
    // `appliedReferenceDelay_` is stored when the LAST slot lands, because
    // callers treat it as "samples pushed from now on reach the new engine".
    startRebuild();
}

void AnalysisThread::drain() {
    // Picked up on THIS thread, like the Locate arm below: a session that
    // started mid-drain would see a meter half-built.
    applyPendingSplRequest();

    if (locateArmRequested_.exchange(false, std::memory_order_acquire)) {
        locateRouteIndex_ = requestedRouteIndex_.load(std::memory_order_relaxed);
        locateBuffer_.arm(requestedCaptureLength_.load(std::memory_order_relaxed));
        locateCapturing_ = true;
    }

    // bus_.numChannels(): the channel count this bus was last prepare()d
    // with (CaptureBus.h) -- the same bound ring()/config-consuming code
    // already trusts, not whatever the device advertised at open time.
    const RoutingPlan plan = planRouting(bus_.config(), bus_.numChannels());

    if (plan.routes.empty()) {
        // No transfer function is routed at all -- the plain single-channel
        // RTA path, exactly as before this task: analysers_[0] carries the
        // band/spectrum readouts (B3's AverageGroup is what gives every
        // OTHER index its own published output, and is out of scope here).
        drainRole(rta::platform::ChannelRole::Measurement, false);
        drainRole(rta::platform::ChannelRole::Reference, true);
        drainOrphans(plan);
        return;
    }

    // One call per distinct reference channel, not one call for the whole
    // plan: see drainPaired's own header comment for why the grouping
    // itself is the property record §11 T11 checks.
    for (int refChannel : plan.distinctReferences) {
        drainPaired(refChannel, plan);
    }
    drainOrphans(plan);
}

void AnalysisThread::drainPaired(int refChannel, const RoutingPlan& plan) {
    auto* refRing = bus_.ring(refChannel);
    if (refRing == nullptr) return;

    const std::size_t hop = channelScratch_[static_cast<std::size_t>(refChannel)].size();
    if (hop == 0) return;

    // This reference's own hop budget, intersected with every route that
    // names it -- NOT with routes naming a different reference, which is
    // the whole point of calling this once per distinct reference rather
    // than once for the whole plan. `analysers_`/`routeHopCounts_` are
    // indexed by each route's POSITION in `plan.routes` (ascending
    // measurement channel), never by `TransferRoute::tfIndex` itself --
    // see `routeHopCount`'s own header comment for why: `tfIndex` is the
    // GROUPING tag two routes here deliberately share, and using it as the
    // array slot would collide two same-reference routes onto one Analyser.
    // Each ring's availability is sampled ONCE, then handed to pairedHopCount
    // (PairedDrain.h): a ring that has vanished contributes 0, which holds the
    // whole group back, the same as the explicit break this used to be.
    std::array<std::size_t, static_cast<std::size_t>(rta::platform::kMaxChannels) + 1> available{};
    std::size_t availableCount = 0;
    available[availableCount++] = refRing->availableToRead();
    // Fable review D1: the ring pointers are fetched ONCE, here, and reused by
    // the hop loop below. ring() turns nullptr the instant a prepare() on the
    // device/message thread shrinks the channel count, and the rings
    // themselves are permanent (CaptureBus.h), so a pointer held from here is
    // still a valid object -- a fresh ring() call between two peeks of one hop
    // could deref null. Indexed by route POSITION; a vanished ring holds the
    // whole group back (availability 0).
    std::array<decltype(bus_.ring(0)), static_cast<std::size_t>(rta::platform::kMaxChannels)>
        measurementRings{};
    for (std::size_t routeIndex = 0; routeIndex < plan.routes.size(); ++routeIndex) {
        const auto& route = plan.routes[routeIndex];
        if (route.referenceChannel != refChannel) continue;
        auto* measurementRing = bus_.ring(route.measurementChannel);
        measurementRings[routeIndex] = measurementRing;
        available[availableCount++] = measurementRing == nullptr ? 0 : measurementRing->availableToRead();
    }
    const std::size_t hops = pairedHopCount(
        std::span<const std::size_t>(available.data(), availableCount), hop);

    for (std::size_t i = 0; i < hops; ++i) {
        // The stop check sits at the top of a whole hop, never between a peek
        // and its discard, so an exit request cannot split a group.
        if (threadShouldExit()) return;
        // Peek every ring in this group BEFORE discarding any of them: a
        // short read on a later one after an earlier one was already
        // discarded would drop a hop from only part of the group, the
        // misalignment PairedDrain.h documents one level down.
        auto& refScratch = channelScratch_[static_cast<std::size_t>(refChannel)];
        if (refRing->peek(refScratch) != hop) break;

        bool allPeeked = true;
        for (std::size_t routeIndex = 0; routeIndex < plan.routes.size(); ++routeIndex) {
            const auto& route = plan.routes[routeIndex];
            if (route.referenceChannel != refChannel) continue;
            auto& measurementScratch =
                channelScratch_[static_cast<std::size_t>(route.measurementChannel)];
            if (measurementRings[routeIndex] == nullptr ||
                measurementRings[routeIndex]->peek(measurementScratch) != hop) {
                allPeeked = false;
                break;
            }
        }
        if (!allPeeked) break;

        refRing->discard(hop);
        for (std::size_t routeIndex = 0; routeIndex < plan.routes.size(); ++routeIndex) {
            const auto& route = plan.routes[routeIndex];
            if (route.referenceChannel != refChannel) continue;
            measurementRings[routeIndex]->discard(hop);

            // THE SPL TAP, and its position is load-bearing. It sits ABOVE
            // the kMaxTransferFunctions check below, because for a route at
            // or past that cap the measurement ring has just been `discard`ed
            // and the loop `continue`s past every consumer -- a tap below the
            // check would drop those channels entirely WHILE THEIR SAMPLES
            // WERE BEING CONSUMED, producing a log short by an unknown amount
            // with NO `Gap`, because `CaptureBus::dropCount` never rises when
            // a ring is drained on purpose. That is
            // memory/a-cap-checked-on-the-drain-path-is-unchecked-on-the-
            // publish-path.md, on this same function, one release later. The
            // SPL meters are NOT `analysers_`: their array is sized by LOGGED
            // channels, and kMaxTransferFunctions is an MTW-memory policy
            // (RoutingPlan.h:25-29), not a channel-count limit.
            //
            // It reads the measurement channel's scratch, which the peek loop
            // above filled for EVERY matching route regardless of position --
            // and must not go in that loop, which can `break` on
            // `allPeeked == false` BEFORE anything is discarded, so a tap
            // there would double-count on the retry.
            feedSpl(route.measurementChannel);

            if (routeIndex >= static_cast<std::size_t>(kMaxTransferFunctions)) continue;
            const auto& measurementScratch =
                channelScratch_[static_cast<std::size_t>(route.measurementChannel)];
            // A slot not yet rebuilt after a device change / Apply holds an
            // Analyser of the PREVIOUS configuration: the hop is consumed (the
            // ring must keep draining, the SPL tap above already ran) but never
            // pushed into it. See AnalyserRebuild.h.
            if (rebuild_.isFresh(routeIndex)) {
                analysers_[routeIndex]->pushPair(refScratch, measurementScratch);
                routeHopCounts_[routeIndex].fetch_add(1, std::memory_order_relaxed);
            }

            // L7-DELAY task F2: feed the SAME hops just pushed to the
            // Analyser into the raw-capture accumulator, when this route is
            // the one a Locate armed -- from these exact scratch buffers,
            // never a second read of the ring (record sec.11.2: "from the
            // same hops the engine already receives").
            if (locateCapturing_ && locateRouteIndex_ >= 0 &&
                routeIndex == static_cast<std::size_t>(locateRouteIndex_)) {
                locateBuffer_.feedHop(refScratch, measurementScratch);
                if (locateBuffer_.isFull()) {
                    auto capture = std::make_shared<LocateCapture>();
                    capture->reference.assign(locateBuffer_.reference().begin(),
                                               locateBuffer_.reference().end());
                    capture->measurement.assign(locateBuffer_.measurement().begin(),
                                                 locateBuffer_.measurement().end());
                    locateCapture_.store(std::move(capture), std::memory_order_release);
                    locateCapturing_ = false;
                }
            }
        }
    }
}

void AnalysisThread::drainRole(rta::platform::ChannelRole role, bool isReference) {
    const int channel = bus_.config().firstChannelWithRole(role);
    if (channel < 0) {
        return;
    }

    // Re-fetched every call rather than cached across iterations -- see the
    // history in this function's git blame for the use-after-free that
    // motivated it; CaptureBus's rings are permanent now (CaptureBus.h's
    // class comment), but a role reassignment can still make a previously
    // valid channel index report absent, which caching would miss.
    auto* ring = bus_.ring(channel);
    if (ring == nullptr) {
        return;
    }

    auto& scratch = channelScratch_[static_cast<std::size_t>(channel)];
    const std::size_t hop = scratch.size();
    // peek() + discard(): drain in whole Analyser-sized hops, so
    // pushMeasurement()/pushReference() always see a frame-aligned chunk
    // rather than whatever fraction of a hop happened to have arrived by
    // this poll. A short remainder is left in the ring for next time.
    if (hop == 0) {
        return;
    }
    // Bounded by what is in the ring NOW, not by `peek() == hop`: a producer
    // that keeps pace with this loop would otherwise hold it past any stop
    // request. Whatever arrives meanwhile is picked up next tick.
    const std::size_t hops = ring->availableToRead() / hop;
    for (std::size_t i = 0; i < hops; ++i) {
        if (threadShouldExit() || ring->peek(scratch) != hop) {
            return;
        }
        ring->discard(hop);
        if (rebuild_.isFresh(0)) {
            if (isReference) {
                analysers_[0]->pushReference(scratch);
            } else {
                analysers_[0]->pushMeasurement(scratch);
            }
        }
        // Research §C4's actual requirement -- "a session with no reference
        // still logs" -- is met EXACTLY here: this channel drains on its own.
        // In the routed path it cannot be, because that drain advances the
        // measurement channel only when the reference can, which is what the
        // `Gap` there reports (SPL-R1).
        feedSpl(channel);
    }
}

void AnalysisThread::publishIfDue() {
    const std::uint32_t now = juce::Time::getMillisecondCounter();
    if (lastPublishMs_ != 0 && (now - lastPublishMs_) < kMinPublishIntervalMs) {
        return;
    }
    const RoutingPlan plan = planRouting(bus_.config(), bus_.numChannels());

    // No snapshot while any slot a snapshot reads is stale: a publish would
    // combine Analysers built for two different configurations (the position
    // average checks the bin grid) or show the previous one's curve. The last
    // published snapshot stays `latest()` meanwhile -- what the stalled thread
    // showed before this sweep existed. A snapshot reads slot 0 and one slot
    // per route.
    const std::size_t readSlots = std::clamp<std::size_t>(
        plan.routes.size(), 1, static_cast<std::size_t>(kMaxTransferFunctions));
    if (rebuild_.freshCount() < readSlots) {
        return;
    }
    lastPublishMs_ = now;

    // Trap T-4: this allocation belongs here, on the analysis thread, at
    // most 20 times a second -- never in the audio callback, which is what
    // test_capture_bus.cpp's allocation test is for.
    //
    // Task F2 wires B3's AverageGroup into this call; the orchestration
    // itself lives in buildPublishedSnapshot() (AnalysisPublish.h) so this
    // file stays under the project's line cap and so that logic is
    // testable with no bus and no thread in the path.
    //
    // The three separate publish costs -- T12's bounded delta, the
    // N-scaling snapshot gather, and this function's fixed base-Snapshot
    // copy -- are measured and explained beside the function they belong
    // to, above publishAverageGroup in measure/AnalysisPublish.h.
    // W0-D: the SPL half. The per-metric window spans are a LOCAL here so
    // nothing allocates during a publish -- see fillSplPublishInput.
    SplPublishInput splInput;
    std::array<std::span<const rta::meter::Block>, kMaxSplMetricWindows> metricWindows{};
    fillSplPublishInput(splInput, metricWindows);

    SnapshotPtr snapshot =
        buildPublishedSnapshot(analysers_, averageGroup_, lastGroupTfIndices_, plan,
                               bus_.totalDrops(), splInput.config != nullptr ? &splInput : nullptr);
    latest_.store(std::move(snapshot), std::memory_order_release);
}

}  // namespace rta::measure
