// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Fable review 2026-12-02, D1 and D3, through a REAL AnalysisThread over a
// REAL CaptureBus (same shape as test_routing_live.cpp).
//   D1: prepare() shrinking the channel count while drainPaired is mid-hop
//       must not dereference a vanished ring (a crash is the failure).
//   D3: a channel with a role but no consumer (a MEAS without a REF) must be
//       drained, so the bus never counts its refused blocks as drops.

#include <catch2/catch_test_macros.hpp>

#include "measure/AnalysisThread.h"

#include <juce_core/juce_core.h>

#include <array>
#include <vector>

using rta::measure::Analyser;
using rta::measure::AnalysisThread;
using rta::platform::CaptureBus;
using rta::platform::ChannelRole;

namespace {

Analyser::Config fastConfig() {
    Analyser::Config config;
    config.fftSize = 64;
    config.hopSize = 16;
    config.sampleRate = 48000.0;
    config.transferFifoDepth = 4;
    config.mtwEnabled = false;
    return config;
}

void pushAll(CaptureBus& bus, int channels, int samplesPerBlock, int blocks) {
    std::vector<float> tone(static_cast<std::size_t>(samplesPerBlock), 0.1f);
    std::vector<const float*> ptrs(static_cast<std::size_t>(channels), tone.data());
    for (int b = 0; b < blocks; ++b) {
        bus.pushFromCallback(ptrs.data(), channels, samplesPerBlock);
    }
}

}  // namespace

TEST_CASE("prepare() shrinking the channel count mid-drain does not crash the paired drain",
          "[analysis_orphans]") {
    CaptureBus bus(4096);
    REQUIRE(bus.config().setRole(0, ChannelRole::Reference));
    REQUIRE(bus.config().setRole(3, ChannelRole::Measurement));
    REQUIRE(bus.config().setRole(5, ChannelRole::Measurement));
    bus.prepare(48000.0, 8);
    bus.setActive(true);

    AnalysisThread thread(bus, fastConfig());

    // The SyntheticInput switch: 8 channels -> 2 and back, as fast as the
    // producer side can, while the thread drains routes whose MEAS rings
    // (ch3, ch5) ring() reports absent at 2 channels.
    const auto deadline = juce::Time::getMillisecondCounter() + 400u;
    int channels = 8;
    while (juce::Time::getMillisecondCounter() < deadline) {
        bus.prepare(48000.0, channels);
        pushAll(bus, channels, 16, 8);
        channels = channels == 8 ? 2 : 8;
        juce::Thread::sleep(1);
    }
    SUCCEED("analysis thread survived");
}

TEST_CASE("an unpaired MEAS and a second MEAS on the plain RTA path never register drops",
          "[analysis_orphans]") {
    // ch0 REF + ch1 MEAS form the route; ch2 MEAS (tf 1) has no REF: orphan.
    CaptureBus bus(4096);
    REQUIRE(bus.config().setRole(0, ChannelRole::Reference));
    REQUIRE(bus.config().setRole(1, ChannelRole::Measurement));
    REQUIRE(bus.config().setRole(2, ChannelRole::Measurement));
    REQUIRE(bus.config().setTransferFunction(2, 1));
    bus.prepare(48000.0, 3);
    bus.setActive(true);

    AnalysisThread thread(bus, fastConfig());

    // ~96000 samples per channel: past the 65536-sample ring an undrained
    // orphan would have overflowed. Paced in bursts so the consumer keeps up.
    for (int burst = 0; burst < 60; ++burst) {
        pushAll(bus, 3, 16, 100);
        juce::Thread::sleep(12);
    }
    juce::Thread::sleep(100);
    CHECK(bus.totalDrops() == 0);
}
