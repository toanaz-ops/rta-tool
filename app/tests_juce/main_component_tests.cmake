# SPDX-License-Identifier: AGPL-3.0-or-later
#
# app/tests_juce/CMakeLists.txt's own 400-line-cap split (PR #43 fix round):
# the rtatool_main_component_tests target, pulled out whole. include()'d
# from that file at the same point it used to sit, with CMAKE_CURRENT_SOURCE_DIR
# unchanged (include() does not enter a new directory scope the way
# add_subdirectory() does), so every relative path below still resolves
# exactly as it did inline.

# --- Pane selector, against a REAL MainComponent (owner decision 2026-09-26)
# test_main_component_panes.cpp needs a real MainComponent -- not a hand-
# copied fixture -- to prove selectPaneView() rebuilds workspace_ through the
# real makePaneFactory AND never touches analysisThread_'s SPL logging. That
# means every dependency MainComponent.h names: DevicePanel, ApiServer
# (rta_httplib), CalibrationSession, the SPL log pipeline, RoutingMatrix,
# AudioIo (rta::platform) -- the same graph rtatool_snapshot already proves
# buildable offscreen for main-live.png (tools/snapshot.cpp's own header
# comment on why that is safe with no device and no message loop).
#
# Reusing RTATOOL_SNAPSHOT_SOURCES rather than a third hand-typed copy of the
# same ~40-file list: this is the SOURCE LIST (which .cpp files to compile),
# not a shared static library -- each target still gets its own objects,
# built with its own JUCE_MODULE_AVAILABLE_* defines (the reason app/
# CMakeLists.txt's own comment gives for not sharing a library between
# rtatool and rtatool_snapshot applies to a shared archive, not to reusing
# which files a THIRD target names). tools/snapshot.cpp itself is removed --
# this target supplies its own Catch2 main instead.
include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/rtatool_snapshot_sources.cmake)
set(RTA_MAIN_COMPONENT_TEST_SOURCES ${RTATOOL_SNAPSHOT_SOURCES})
list(REMOVE_ITEM RTA_MAIN_COMPONENT_TEST_SOURCES "${CMAKE_SOURCE_DIR}/tools/snapshot.cpp")
# RTATOOL_SNAPSHOT_SOURCES' remaining entries are relative to app/ (the
# directory app/CMakeLists.txt's own include() resolves them from) -- this
# CMakeLists.txt is a different directory, so re-root every entry onto an
# absolute, unambiguous path rather than relying on CMAKE_CURRENT_SOURCE_DIR.
list(TRANSFORM RTA_MAIN_COMPONENT_TEST_SOURCES PREPEND "${CMAKE_SOURCE_DIR}/app/")

add_executable(rtatool_main_component_tests
    test_main_component_panes.cpp
    # ALIGN-R8's XOVER coverage (PR #45), split across fix rounds (400-line
    # cap): round 1 in the first file, round 2's MEDIUM A/B + gap D in the
    # second, round 3's TraceLibrary::clear() survival in the third.
    test_main_component_panes_xover.cpp
    test_main_component_panes_xover_round2.cpp
    test_main_component_panes_xover_round3.cpp
    # Z2: applied-delay restoration reaches the pane (docs/dsp/2026-11-09-xover-applied-delay.md).
    test_main_component_panes_xover_applied_delay.cpp
    # Fix round MEDIUM F1: item 4's rail-scroll fix had no test.
    test_main_component_rail_layout.cpp
    # H8 6a: 1366x768 / minimum-size layout proof (GEN/OUT, START).
    test_main_component_small_screen.cpp
    # HW-176: + PANE / - PANE against a real MainComponent, and STORE per kind.
    test_main_component_pane_multi.cpp
    test_main_component_store_multi.cpp
    test_main_component_fault_slot.cpp
    # test_main_component_session.cpp: SAVE/OPEN SESSION against a real
    # MainComponent. test_main_component_session_fixround.cpp is its own
    # 400-line-cap split (PR #43 fix round). test_main_component_session_
    # path_guard.cpp is the fix round 2 MEDIUM R2-2 broad structural guard --
    # a separate file rather than growing fixround.cpp past its own cap.
    test_main_component_session.cpp
    test_main_component_session_fixround.cpp
    test_main_component_session_path_guard.cpp
    # test_main_component_session_multipane.cpp: F4 (docs/HUMAN-QA-QUEUE.md
    # D11) -- Save used to collapse a multi-pane workspace to one pane on
    # re-save. New file rather than growing fixround.cpp/path_guard.cpp,
    # both already near the 400-line cap.
    test_main_component_session_multipane.cpp
    # test_main_component_session_overwrite.cpp: F6 (docs/HUMAN-QA-QUEUE.md
    # D11) -- Save had no overwrite prompt. Same reason as multipane.cpp
    # above for being a new file.
    test_main_component_session_overwrite.cpp
    # test_main_component_store.cpp: station-3 STORE button (T5/T6/T7) --
    # against a real MainComponent, same shape as test_main_component_panes.cpp.
    # Also carries K8's multi-TRANSFER-pane readout case.
    test_main_component_store.cpp
    # test_synthetic_loopback.cpp: sweep-IR wave A (T1/T2) -- SyntheticInput
    # rendering the OutputEngine, and LOCATE reaching a suggestion in SYNTHETIC.
    test_synthetic_loopback.cpp
    # ALIGN-UI wave A: the second loopback output (T0), and the ALIGN pane
    # against a real MainComponent (T5 selector, T6 acceptance).
    test_synthetic_loopback_multi.cpp
    test_synthetic_pacing.cpp
    test_main_component_align.cpp
    test_main_component_align_defaults.cpp
    test_main_component_align_ir.cpp
    test_main_component_align_ir_cycle.cpp
    test_main_component_panes_align.cpp
    # RT60-UI lane wave A: the seventh pane (T3/T4) and Option A through the real
    # SWEEP button against the SYNTHETIC comb room (T5).
    test_main_component_panes_rt60.cpp
    test_main_component_rt60.cpp
    test_main_component_panes_rt60_b.cpp
    test_main_component_rt60_b.cpp
    # H9 / L4c task A3: the IR-gate pane against a real MainComponent.
    test_ir_pane_view.cpp
    test_ir_pane_view_h10.cpp
    # H11 W3: LOAD WAV / ANALYSE from real WAV and AIFF files, and the L2 shade case lives in test_ir_pane_view.cpp.
    test_wav_transfer_file.cpp
    # H12 T4: LOAD MEAS WAV / CLEAR MEAS and the two-file ANALYSE, real float32 files incl. bext.
    test_wav_pair_file.cpp
    # test_main_component_export.cpp: D7 (docs/HUMAN-QA-QUEUE.md, PR #43 r4
    # item 14) -- exportReportClicked()'s catch branch had no test at all.
    test_main_component_export.cpp
    # L7-EQ UI wave A (docs/plans/2026-09-29-eq-ui-lane-plan.md): the EQ pane
    # against a real MainComponent (T4/T5), and the EQ exports through
    # MainComponentEq's perform* halves (T6).
    test_main_component_panes_eq.cpp
    test_main_component_panes_eq_widgets.cpp
    test_main_component_eq_chart_mask.cpp
    test_main_component_eq_export.cpp
    # L7-EQ UI wave B: VERIFY / ADOPT through the real pane and MainComponent,
    # and the LOCATE / CAL mutual-exclusion guards in both directions.
    test_main_component_eq_verify.cpp
    # SWEEP wave C: the SWEEP button against a real MainComponent (T6), and the
    # XOVER axis guard (T7).
    test_main_component_sweep.cpp
    test_main_component_panes_xover_axis.cpp
    # H7 wave A2 (T3/T4): the rail's GEN / - / + controller and its mutual
    # exclusion with every measurement, against a real MainComponent.
    test_main_component_generator.cpp
    # H7 wave B1: signal / frequency / outputs (T6, T7) and FOLLOW GEN measurement level (T13).
    test_main_component_generator_b.cpp
    test_main_component_generator_follow.cpp
    test_main_component_generator_own.cpp
    ${RTA_MAIN_COMPONENT_TEST_SOURCES}
)

target_include_directories(rtatool_main_component_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    # ../tests: reuses app/tests/CodeLines.h, like rtatool_routing_live_tests.
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests
    # app/dev-support: SyntheticSnapshot.h/.cpp's home, pulled in transitively
    # through RTATOOL_SNAPSHOT_SOURCES above (SyntheticSnapshot.cpp's own
    # self-include is "dev-support/SyntheticSnapshot.h").
    ${CMAKE_CURRENT_SOURCE_DIR}/..)

target_link_libraries(rtatool_main_component_tests PRIVATE
    RtaToolFonts
    az_ui
    rta::core
    rta::platform
    rta_httplib
    juce::juce_gui_extra
    juce::juce_audio_formats
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags
    Catch2::Catch2WithMain
)

target_compile_definitions(rtatool_main_component_tests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    # Fix round LOW F6: this target includes MainComponentTestAccess.h --
    # see that header's own compile-time guard.
    RTA_MAINCOMPONENT_TEST_ACCESS=1
)

catch_discover_tests(rtatool_main_component_tests TEST_PREFIX "main_component/")

# --- Fable review 2026-12-02 D1/D3: AnalysisThread orphan drain + prepare() churn
# Added to rtatool_routing_live_tests (defined in CMakeLists.txt) from here because
# CMakeLists.txt is at its 400-line cap. Same real AnalysisThread/CaptureBus shape
# as test_routing_live.cpp.
target_sources(rtatool_routing_live_tests PRIVATE test_analysis_thread_orphans.cpp)
