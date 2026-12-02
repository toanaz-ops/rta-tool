// SPDX-License-Identifier: AGPL-3.0-or-later
// Part of RTA Tool -- app/src/measure. AnalysisThread's thread loop, split off
// AnalysisThread.cpp (400-line cap) along the real seam: this file decides WHEN
// things run each tick; AnalysisThread.cpp is what they do. See
// docs/plans/2026-08-27-audioio-rta-impl-plan.md section 3.4.
#include "measure/AnalysisThread.h"

#include <algorithm>
#include <array>
#include <exception>
#include <new>
#include <stdexcept>

namespace rta::measure {

namespace {

// Poll granularity: how often run() wakes to check for new samples even
// with nothing to do. Short enough that a hop's worth of audio at any
// reasonable buffer size is never left waiting more than one tick.
constexpr int kPollMs = 10;


}  // namespace

void AnalysisThread::run() {
    // Trap T-3, verbatim: wrap the whole body, record the message as a
    // fault, stop cleanly. Nothing below this point may let an exception
    // reach juce::Thread's caller.
    try {
        runBody();
    } catch (const std::exception& e) {
        recordFault(rta::platform::Fault::Kind::DeviceError, e.what());
        bus_.detachConsumer();
    } catch (...) {
        recordFault(rta::platform::Fault::Kind::DeviceError,
                     "AnalysisThread::run: unknown exception");
        bus_.detachConsumer();
    }
    // Detached on a fault: this thread is gone, and a gate raised by the next
    // prepare() would never be lowered -- the callback would write nothing
    // for the rest of the process. Detached, prepare() raises no gate.
}

void AnalysisThread::runBody() {
    while (!threadShouldExit()) {
        wait(kPollMs);
        if (threadShouldExit()) {
            return;
        }
        if (throwNextTick_.exchange(false, std::memory_order_acquire)) {
            throw std::runtime_error("injected analysis fault");
        }

        // Before any read of this tick: empties every ring behind the
        // producer gate after a prepare() or a change of written channels.
        // Never in prepare() itself: only this thread may write a read index.
        bus_.serviceResyncAsConsumer();
        rebuildAnalysersIfEpochChanged();
        applyPendingReferenceDelay();
        stepRebuild();

        // While the gate is up and not yet acknowledged the rings still hold
        // the previous session: reading them now would splice it into the
        // fresh Analysers. They are emptied, not read.
        if (!bus_.resyncPending()) {
            drain();
        }

        publishIfDue();
    }
}

// Fable review D3: drains (and SPL-feeds) every channel the callback writes --
// role other than Unused -- that no analyser consumes: an unpaired MEAS/REF, or
// a second MEAS/REF on the plain RTA path. Left alone its ring fills in ~1.4 s
// and every refused block raises `totalDrops()`, which SWEEP/LOCATE read as
// "the machine is too slow".
void AnalysisThread::drainOrphans(const RoutingPlan& plan) {
    using rta::platform::ChannelRole;
    using rta::platform::kMaxChannels;

    std::array<bool, static_cast<std::size_t>(kMaxChannels)> consumed{};
    const auto mark = [&consumed](int channel) {
        if (channel >= 0 && channel < kMaxChannels) consumed[static_cast<std::size_t>(channel)] = true;
    };
    if (plan.routes.empty()) {
        // The plain RTA path: drainRole() takes only the FIRST of each role.
        mark(bus_.config().firstChannelWithRole(ChannelRole::Measurement));
        mark(bus_.config().firstChannelWithRole(ChannelRole::Reference));
    } else {
        for (const auto& route : plan.routes) {
            mark(route.measurementChannel);
            mark(route.referenceChannel);
        }
    }

    const int channels = std::min(bus_.numChannels(), kMaxChannels);
    for (int channel = 0; channel < channels; ++channel) {
        if (consumed[static_cast<std::size_t>(channel)] ||
            bus_.config().role(channel) == ChannelRole::Unused) {
            continue;
        }
        auto* ring = bus_.ring(channel);
        if (ring == nullptr) continue;
        auto& scratch = channelScratch_[static_cast<std::size_t>(channel)];
        const std::size_t hop = scratch.size();
        if (hop == 0) continue;
        const std::size_t hops = ring->availableToRead() / hop;
        for (std::size_t i = 0; i < hops; ++i) {
            if (threadShouldExit() || ring->peek(scratch) != hop) return;
            ring->discard(hop);
            feedSpl(channel);
        }
    }
}

void AnalysisThread::rebuildAnalysersIfEpochChanged() {
    const std::uint64_t epoch = bus_.epoch();
    if (epoch == lastEpoch_) {
        return;
    }
    lastEpoch_ = epoch;
    // The ring side of this reset is runBody()'s serviceResyncAsConsumer(),
    // gated on the bus's resync flag rather than on this epoch. The Analyser
    // side is startRebuild(): every slot is stale from this call on, so the
    // drain of THIS tick already refuses to feed any of them, and every
    // position is rebuilt, since a device reconfiguration invalidates every
    // engine.
    startRebuild();
}

void AnalysisThread::startRebuild() {
    Analyser::Config cfg = baseConfig_;
    const double rate = bus_.sampleRate();
    if (rate > 0.0) {
        cfg.sampleRate = rate;
    }
    rebuild_.begin(cfg);
}

void AnalysisThread::stepRebuild() {
    if (!rebuild_.pending()) {
        return;
    }
    try {
        rebuild_.step(analysers_, [this](const Analyser::Config& cfg) {
            if (failRebuildsForTest_.load(std::memory_order_relaxed) > 0) {
                failRebuildsForTest_.fetch_sub(1, std::memory_order_relaxed);
                throw std::bad_alloc();
            }
            return std::make_unique<Analyser>(cfg);
        });
    } catch (const std::bad_alloc&) {
        // ~53 MB per Analyser: the one allocation here that can realistically
        // fail. The slot stays stale (never fed, never published), so the
        // operator sees a frozen display -- the fault slot says why, once per
        // sweep, and the next tick retries.
        if (!rebuildFaultRecorded_) {
            rebuildFaultRecorded_ = true;
            recordFault(rta::platform::Fault::Kind::Recovering,
                        "analyser rebuild failed: out of memory (retrying)");
        }
        return;
    }
    if (!rebuild_.pending()) {
        if (rebuildFaultRecorded_) {
            // Recovered: replace the recoverable fault with None (the sequence
            // moves, so the panel repaints and drops the text).
            rebuildFaultRecorded_ = false;
            recordFault(rta::platform::Fault::Kind::None, "");
        }
        appliedReferenceDelay_.store(rebuild_.config().referenceDelaySamples,
                                     std::memory_order_release);
    }
}

}  // namespace rta::measure
