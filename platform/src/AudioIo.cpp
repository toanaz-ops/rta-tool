// SPDX-License-Identifier: AGPL-3.0-or-later
// Part of RTA Tool -- rta_platform.
//
// Lifecycle (start/stop) and the three AudioIODeviceCallback overrides that
// are NOT the hot callback body. Device enumeration/configuration is split
// into AudioIo_Devices.cpp purely to keep both files under the 400-line cap
// (plan §3.3) -- both define methods of the same class.
#include "rta/platform/AudioIo.h"

namespace rta::platform {

namespace {

// Requested channel counts for AudioDeviceManager::initialise*(). Both sides
// now ask for the full role-table width (kMaxChannels, covering a MADI or
// Dante interface): L7-OUT (decision record docs/dsp/2026-09-06-l7-output-
// path.md sec.5) lifts the output side from a hardcoded stereo pair to match
// the input side's own ceiling -- "the table would be a lie about its own
// width" otherwise, since a wizard stepping through boxes needs to address
// channel 3 or 7, not just 0/1. JUCE opens as many as the device actually
// has, never more, so this is a ceiling, not a promise; OutputEngine::render
// bounds every write against numOutputChannels RECEIVED this block (record
// sec.5's bounds rule), so a smaller device is safe regardless of what was
// requested here. Whether a real interface refuses a 64-output request is a
// hardware question (record sec.13.1) with a one-line fallback -- lower this
// constant to the device's own count -- not a design fork.
constexpr int kRequestedInputChannels = kMaxChannels;
constexpr int kRequestedOutputChannels = kMaxChannels;

}  // namespace

bool AudioIo::start() {
    if (running_.load(std::memory_order_acquire)) {
        return true;
    }

    // A device error clears running_ but leaves us attached (fable-review D2):
    // release the dead session before opening a new one, so the callback is
    // never registered twice and bus_/output_ are never left armed.
    detach();

    // Switch device type first if the desired one differs from what is
    // currently selected. JUCE opens a device of the new type synchronously,
    // or silently keeps the current one if the requested type is not
    // registered (decision record) -- currentState() is how a caller finds
    // out which one actually happened.
    if (desiredDeviceType_.isNotEmpty() &&
        deviceManager_.getCurrentAudioDeviceType() != desiredDeviceType_) {
        deviceManager_.setCurrentAudioDeviceType(desiredDeviceType_, true);
    }

    const juce::String error =
        desiredDeviceName_.isEmpty()
            ? deviceManager_.initialiseWithDefaultDevices(kRequestedInputChannels,
                                                            kRequestedOutputChannels)
            : deviceManager_.initialise(kRequestedInputChannels, kRequestedOutputChannels,
                                         nullptr, true, desiredDeviceName_, nullptr);

    if (error.isNotEmpty()) {
        recordFault(Fault::Kind::OpenFailed, error.toStdString());
        return false;
    }

    // Whatever went wrong last time no longer applies.
    recordFault(Fault::Kind::None, {});

    // If the device is already running, audioDeviceAboutToStart() fires
    // before this call returns.
    deviceManager_.addAudioCallback(this);
    attached_.store(true, std::memory_order_release);
    running_.store(true, std::memory_order_release);
    return true;
}

void AudioIo::stop() {
    // running_ may already be false because audioDeviceError() cleared it
    // from the device thread; the callback is still registered and the
    // device still open in that case (fable-review D2), so teardown is gated
    // on attached_ (message thread only), not on running_.
    running_.store(false, std::memory_order_release);
    detach();
}

void AudioIo::detach() {
    // Tear down exactly once even if called twice (stop() then ~AudioIo()).
    if (!attached_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    // No auto-reconnect lives here (decision record) -- this is the FULL
    // extent of what stop() does: mark the bus inactive, release the
    // callback, close the device. Nothing retries.
    bus_.setActive(false);

    // removeAudioCallback() blocks until the audio thread has released the
    // callback, so it must never be called from the audio thread itself.
    deviceManager_.removeAudioCallback(this);
    deviceManager_.closeAudioDevice();
}

bool AudioIo::isRunning() const noexcept {
    return running_.load(std::memory_order_acquire);
}

void AudioIo::setDesiredDeviceType(std::string typeName) {
    desiredDeviceType_ = juce::String(typeName);
}

void AudioIo::setDesiredDevice(std::string deviceName) {
    desiredDeviceName_ = juce::String(deviceName);
}

void AudioIo::recordFault(Fault::Kind kind, const std::string& message) {
    const std::lock_guard<std::mutex> lock(faultLock_);
    fault_.kind = kind;
    fault_.message = message;
    ++fault_.sequence;
}

Fault AudioIo::lastFault() const {
    const std::lock_guard<std::mutex> lock(faultLock_);
    return fault_;
}

//==============================================================================
// juce::AudioIODeviceCallback -- the real-time audio thread and its two
// device-thread neighbours.

void AudioIo::audioDeviceIOCallbackWithContext(
    const float* const* inputChannelData, int numInputChannels,
    float* const* outputChannelData, int numOutputChannels, int numSamples,
    const juce::AudioIODeviceCallbackContext& /*context*/) {
    // Decision record, row 1 / plan §9.1 trap: FTZ/DAZ must be the FIRST
    // statement in this function, before anything else touches a float.
    // Without it, filter/accumulator state that decays toward digital
    // silence (an engineer muting a channel) can settle into the subnormal
    // range and never reach exact zero; subnormal SSE arithmetic traps to
    // microcode. Measured in production (handsfree's AudioEngine, same
    // callback shape): ~80x CPU with denormals enabled versus flushed
    // (77 ms/s vs 0.9 ms/s of audio). `check_callback_shape.cmake`
    // (platform/tests/) greps this exact function for the violation.
    const juce::ScopedNoDenormals noDenormals;

    // Plan §1.2: the callback is reduced to these two calls. Every rule the
    // decision record states about the callback body -- bounds against the
    // channel count THIS block actually received, count rather than
    // swallow short writes, do nothing when the bus is inactive -- lives
    // inside pushFromCallback (rta_platform_types::CaptureBus), which takes
    // plain C arrays and is therefore provable with no device at all.
    bus_.pushFromCallback(inputChannelData, numInputChannels, numSamples);

    // L7-OUT (decision record docs/dsp/2026-09-06-l7-output-path.md sec.6-7):
    // renders the active generator source through its two gate stages and
    // fans it out to every routed output, clearing every channel it was
    // handed that is NOT currently receiving signal. This one call is the
    // ENTIRE output-side contract now -- it satisfies JUCE's write-or-clear
    // requirement (every output channel is written OR cleared) by itself,
    // replacing the old unconditional clear loop; see OutputEngine::render
    // for the real-time-safety accounting (record sec.7).
    output_.render(outputChannelData, numOutputChannels, numSamples);
}

void AudioIo::audioDeviceAboutToStart(juce::AudioIODevice* device) {
    if (device == nullptr) {
        return;
    }

    const double sampleRate = device->getCurrentSampleRate();

    // The channel count to prepare rings for: what the device reports active
    // on the input side, clamped to kMaxChannels. This is DIFFERENT from the
    // "channel count the callback actually received" bounds rule -- that one
    // (decision record) is enforced per-block inside pushFromCallback against
    // whatever numInputChannels arrives with THAT call, which can be lower
    // than this if the device delivers fewer channels than advertised. This
    // number only decides how many rings exist to be written into.
    const int activeInputs = device->getActiveInputChannels().countNumberOfSetBits();
    const int numChannels = activeInputs > kMaxChannels ? kMaxChannels : activeInputs;

    // Decision record: "audioDeviceAboutToStart retargets rate-dependent
    // state AND drains every ring". CaptureBus::prepare() retargets the rate
    // and channel count and bumps the epoch; it does NOT touch any ring
    // (RingBuffer::reset() writes the consumer's read index, which races a
    // live AnalysisThread -- see CaptureBus.h). The drain is the CONSUMER's:
    // prepare() raises a producer gate and AnalysisThread empties every ring
    // and lowers it (serviceResyncAsConsumer), so every ring restarts empty
    // on one callback boundary. No capacity
    // argument: every ring was sized once, in bus_'s constructor, at the fixed
    // kFixedRingCapacitySamples. prepare() is safe to call here with no extra
    // synchronisation for the write side: JUCE invokes this BEFORE inserting
    // the callback into its dispatch list, so the audio thread cannot be
    // inside pushFromCallback yet.
    bus_.prepare(sampleRate, numChannels);

    // L7-OUT (decision record docs/dsp/2026-09-06-l7-output-path.md sec.4-5):
    // the OUTPUT-side mirror of bus_.prepare() above -- same slot, same
    // "safe here, no extra synchronisation" reasoning (the callback is not
    // inserted yet). Bumps output_'s own epoch, disarms whatever source was
    // armed, and rescales every gate's ramp length to the new rate. Mirrors
    // the input side's own clamp: what the device reports active on the
    // OUTPUT side, clamped to kMaxChannels.
    const int activeOutputs = device->getActiveOutputChannels().countNumberOfSetBits();
    const int numOutputs = activeOutputs > kMaxChannels ? kMaxChannels : activeOutputs;
    output_.prepare(sampleRate, numOutputs);

    // Only NOW does the callback start doing anything: setActive(true) after
    // prepare() has finished, never before.
    bus_.setActive(true);
}

void AudioIo::audioDeviceStopped() {
    // Decision record: "the callback defensively checks a validity atomic" --
    // on some platform/JUCE combinations the callback keeps firing after
    // closeAudioDevice(). Marking the bus inactive HERE, on the device
    // thread, before stop() proceeds to remove the callback and close the
    // device, is what makes pushFromCallback's isActive() check meaningful
    // for that window rather than a check against state that is always true
    // until it is too late.
    bus_.setActive(false);
}

void AudioIo::audioDeviceError(const juce::String& errorMessage) {
    running_.store(false, std::memory_order_release);

    // A device error is the THIRD way the device dies, alongside stop() and
    // audioDeviceStopped() -- both of those already mark the bus inactive
    // (see audioDeviceStopped()'s comment above for why that matters), but
    // this path previously left it armed. Set it here, before recordFault()
    // takes the mutex, so the window in which a stray callback could still
    // be accepted is as short as possible.
    bus_.setActive(false);

    // RETAIN the message rather than only logging it -- without this the
    // device panel goes dark with the reason available nowhere in the UI.
    // Runs on the device thread, never the audio callback (trap T-8).
    recordFault(Fault::Kind::DeviceError, errorMessage.toStdString());

    juce::Logger::writeToLog("AudioIo device error: " + errorMessage);
}

}  // namespace rta::platform
