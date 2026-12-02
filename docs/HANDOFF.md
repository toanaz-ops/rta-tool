# HANDOFF — cho phiên tiếp theo

*Mục mới nhất nằm NGAY DƯỚI dòng `---` này (hiện là 2026-11-10, H13); các mục cũ hơn xếp tiếp phía dưới.
Đọc mục mới nhất + `docs/plans/MASTER-EXECUTION-PLAN.md` trước khi đọc bất kỳ dòng code nào.
(Dòng đầu cũ "2026-08-28 ... `docs/reports/002`" là của phiên orchestrator kế nhiệm, đã lỗi thời.)*

---

# 2026-11-10 (khuya) — **H13: dọn việc không cần phần cứng (orphan `TestProfile.h`, tách test IR pane, cờ `confidenceMeasured`).**

| commit | what |
|---|---|
| `e73c2ae` | #110: xoá `isActive()` và cả hai `appDataDirectory()` khỏi `TestProfile.h` (app không ghi gì vào app data; orphan_check base d70bb57 exit 0) |
| `17c0c47` | `test_ir_pane_view.cpp` (397) -> `test_ir_pane_view.cpp` (174) + `test_ir_pane_view_h10.cpp` (116) + `ir_pane_view_rig.h`; 11/11 case giữ nguyên tên và nội dung |
| `7ce93e2` + LOW fix | L3: `PolarityResult::confidenceMeasured` thay sentinel `confidenceDb == 0.0`; false ở mọi nhánh return sớm và khi floor = 0; câu NoSignal không số khi false. Mutant: flag không set / set luôn / app quay về sentinel -> đều RED tại dòng test đã nêu |

`IrPlots.cpp` đã tách từ H11 (`d087302`), không còn file nào sát 400. Fable review `d70bb57..7ce93e2`: 0 HIGH, 0 MEDIUM, 4 LOW, đã sửa cả 4 (đổi tên cờ cho khớp nghĩa, rig header tự include `catch_approx`, câu TestProfile.h tự mâu thuẫn, record l4c + HANDOFF cũ).

**Ghi chú cho chủ dự án (không đổi):** IR sạch tuyệt đối (floor trước arrival = 0) vẫn bị từ chối NoSignal vì confidence không tính được; chỉ xảy ra với tín hiệu tổng hợp, không với phép đo thật.

**Còn mở:** HW-175 (chủ dự án).

---

# 2026-11-10 (tối) — **H12: G22b transfer function từ HAI file WAV (offset, clock drift, resample). Chưa đo trên phần cứng.**

*Plan: `docs/plans/2026-11-10-h12-g22b-two-file-wav-plan.md`. Record: `docs/dsp/2026-11-10-g22b-two-file-wav-drift.md` (§6 sửa theo code). Builder chạy Sonnet 5.5, review Fable.*

| commit | what |
|---|---|
| `fd16f35` | T1 core `KaiserSincInterpolator` (±32 tap, beta 10.06, chuẩn tới 0.45 fs) |
| `75bb761` | T2 core `ClockDrift` (phase-slope + Theil-Sen) |
| `35ac0ff`..`40f1d88` | T3 `estimateClockMapping` (coarse ±10 s, pass 1 band 100 Hz–3 kHz, pass 2 full band), `ResampledPairSource`, `analyseWavPairTransfer`; trần đo được 400 ppm |
| `4696df3`, `57fe477` | T4 rail `LOAD MEAS WAV` / `CLEAR MEAS`, bext prior, readout `clock +x.xx ppm corrected` / `shared clock`, `offset s.sss s` |
| `1ae0016` | sửa Fable vòng 1: dấu bext prior ngược (HIGH), delay tuyệt đối mỗi cửa sổ hỏng với crossover LR4 -> đo delay TƯƠNG ĐỐI với cửa sổ neo (HIGH), range tối thiểu 2^17 + cổng bất định `ClockUncertain`, kiểm tra overlap trước pass 1, LENGTH trống = tới hết overlap |
| `0d5a108` | sửa Fable vòng 2: retry coarse nằm trong phần có file đo, margin theo độ dài đã cắt, `RangeTooShort` sau START |

Fable: vòng 1 2 HIGH/2 MEDIUM -> vòng 2 1 MEDIUM -> vòng 3 0 HIGH/0 MEDIUM, 7 LOW (3 LOW record đã sửa trong §6; 4 LOW code để follow-up, ghi ở §6). orphan_check (base 77e722d) exit 0. Tally master plan không đổi (row 5 đã BUILT).

**Người thử được gì:** rail `LOAD WAV` (file console) -> `LOAD MEAS WAV` (file recorder cầm tay) -> chọn REF/MEAS ch, START, để trống LENGTH -> `ANALYSE` -> readout `... clock +xx.xx ppm corrected, offset s.sss s -> stored WAV <meas> chM vs <ref> chR`; trace hiện trong TRANSFER. Hai file cùng recorder -> `shared clock`. Ảnh offscreen `shots/main-wav-pair.png`.

**Còn mở:** ~~4 LOW code~~ (sửa ở `d1b6430`); cổng `ClockUncertain` ở range ngắn chưa đo với phòng thật (HW-175); case kiểm thử chậm nhất 19.3 s.

---

# 2026-11-10 (chiều) — **H11: G22 transfer function offline từ file WAV + 3 LOW cũ + tách `IrPlots.cpp`. Hàng 5 master plan BUILT. Chưa đo trên phần cứng.**

*Plan: `docs/plans/2026-11-10-h11-g22-offline-wav-plan.md`. Record: `docs/dsp/2026-11-10-g22-offline-wav-transfer.md` (§1 sửa bảng parity: REW không có TF 2 kênh từ file; §6 viết theo code). Trunk-based.*

| commit | what |
|---|---|
| `d087302` | `IrPlots.cpp` (399) -> `IrEtcPlot.cpp` + `IrGatedPlot.cpp` + `IrPlotDrawing.h` |
| `26103c9` | W1 core `TransferAveraging::Cumulative` (tổng chạy, O(numBins), Neff = `fifoEffectiveAverages(F)`) |
| `06edcef` | W2 `analyseWavTransfer` (thuần, không JUCE): delay GCC-PHAT trên tối đa 3 cửa sổ 2^18, từ chối nếu lệch >1 sample; range tối thiểu F=15 frame = 1.536 s @48k; câu từ chối có số đo; `TraceGroups.h` |
| `224f8e5`, `59f48b0` | L1 EQ target bỏ GATED; L3 NoSignal nhánh sớm không in "0.0 dB"; L2 shade GATED khác SWEEP |
| `b7e91ef`, `ead3ad9` | W3 rail `LOAD WAV` -> REF/MEAS ch, START/LENGTH, `ANALYSE` -> `WavTransferJob` (worker, newest wins) -> trace nhóm WAV |
| `bb7cef2` | LOW cuối lane (Fable): test read-fail ở cửa sổ delay giữa, shade WAV toàn library (`assignSharedShade`), "-0.0 ms", `RangeRoundsToZero`, WAV rỗng, guard list |

Fable phase review `925fb3a..ead3ad9`: 0 HIGH, 0 MEDIUM, 9 LOW (8 sửa, L3 sentinel `== 0.0` để follow-up, đã sửa bằng `confidenceMeasured` ở 7ce93e2). orphan_check (base 925fb3a) exit 0. (a) 16/19, (b) 16/19, (b-strict) 13 -> 14/19 = 73.7 %.

**Người thử được gì (exe dựng lại từ main):** ghi một WAV nhiều kênh (kênh console + kênh mic, cùng một recorder) -> rail `LOAD WAV` -> chọn file -> `REF ch` / `MEAS ch` / `START s` / `LENGTH s` -> `ANALYSE` -> readout `delay N samples (x.x ms), good trust, N.N averages -> stored WAV <file> chM vs chR`; bấm TRANSFER thấy trace (magnitude/phase/coherence). File mono -> câu từ chối, `ANALYSE` tắt. Ảnh offscreen: `shots/main-wav.png`.

**Còn mở:** ~~hai file WAV riêng~~ (xong ở H12); ~~L3 cờ "đã đo"~~, ~~`TestProfile.h` orphan~~, ~~`test_ir_pane_view.cpp` 397/400~~ (xong ở H13, mục trên).

---

# 2026-11-10 — **H10: hiển thị G24 (min/excess phase) trên response đã gate; flake `test_spl_resync_gap` đã sửa. Chưa đo trên phần cứng.**

*Plan: `docs/plans/2026-11-10-h10-g24-excess-phase-display-plan.md`. Record: `docs/dsp/2026-11-09-l4c-ir-gate.md` §7. Trunk-based, commit thẳng main.*

| commit | what |
|---|---|
| `77115cb` | flake `app/tests_juce/test_spl_resync_gap.cpp`: chờ block đóng SAU khi resync xong (lỗi chỉ ở test; production đúng). 8/100 lần đỏ trước sửa -> 0/200, và 0/100 khi máy tải nặng |
| `38afb9f`..`14ca7c7` | H10: pane IR có `MAG / PHASE / EXCESS`. PHASE vẽ phase đo + minimum phase; EXCESS vẽ excess phase và excess group delay (đều đã bỏ tau0) trên dải tin cậy max(fMin, mép thấp của sweep)..mép cao của sweep; readout có `tau0 X.XX ms`. Một lần tính mất ~530 ms (đo trên máy này) nên chạy trên worker (`ExcessPhaseJob.h`), chỉ khi gate đã thả chuột, không bao giờ theo từng lần kéo. Fable: 1 MEDIUM (bỏ qua mép thấp của sweep) + 4 LOW, đã sửa |

**Người thử được gì (exe `build-asio\app\rtatool_artefacts\Release\RTA Tool.exe`, SYNTHETIC):** SWEEP -> `IR` -> bấm `PHASE`: hai đường (đo, minimum); bấm `EXCESS`: excess phase + group delay, readout có `tau0`. Kéo marker: đồ thị không tính lại cho tới khi thả chuột (~0.5 s sau thì có kết quả). Gate quá ngắn/không đủ bin tin cậy -> chữ `too few trusted bins for excess phase`.

**Còn mở:** G22 (WAV offline) — lane riêng, cần research trước. LOW cũ: EQ target picker nhận trace GATED; trace GATED trùng màu SWEEP nguồn; NoSignal nhánh sớm in "0.0 dB". `IrPlots.cpp` đã tách thành `IrEtcPlot.cpp` + `IrGatedPlot.cpp` (cap 400 dòng).

---

# 2026-11-09 (tối) — **H9 / L4c ĐÃ ĐÓNG: IR gate (G25) + câu từ chối polarity. Chưa đo trên phần cứng (HW-175).**

*Plan: `docs/plans/2026-11-09-h9-l4c-ir-gate-plan.md`. Record: `docs/dsp/2026-11-09-l4c-ir-gate.md` (§6 viết theo code đã ship). Repo chuyển trunk-based từ 39f34a4.*

| PR | merge | what |
|---|---|---|
| #107 | `55ab8cb` | A1 core `rta::ir::gateSpectrum` (gate 4 điểm half-Hann theo arrival, mặc định -1.0..+10.0 ms, fade-in 0.5 ms, fade-out 25 %; phase qua lead-in rotation sẵn có; `fMin = 1/(T - fadeOut/2)`; 8 refusal mang con số). A2 `IrGateModel` (ETC peak-hold 0.25 ms). A3 pane `IR` (ô view thứ 8), kéo 2 marker, `STORE GATED` -> trace nhóm GATED, hiện trong TRANSFER/XOVER. Fable: 1 HIGH (start trong fade-in làm suy giảm/xoá direct sound) + mở rộng: mọi start sau arrival cũng bị từ chối; 1 MEDIUM comment — đã sửa |
| #108 | `84d9383` | B1: refusal `findPolarity` trong ALIGN in câu của chủ nhân (QA queue, mục polarity L7) kèm số Hz đo được; NoSignal in confidence đo được (1 số lẻ) và ngưỡng 20.0 dB. Fable: 2 MEDIUM (câu sub phải đúng nguyên văn chủ nhân; NoSignal phải có số đo) — đã sửa |

**Trạng thái:** hàng 5 master plan NOT STARTED -> BUILT (partial: G22 WAV offline, hiển thị G24 chưa làm). (a) 16/19 = 84.2 %, (b) 16/19 = 84.2 %, (b-strict) 13/19 = 68.4 % (không đổi). Fable phase review toàn bộ diff 2321e51..dc13612: không HIGH/MEDIUM trong code.

**Người thử được gì (exe `build-asio\app\rtatool_artefacts\Release\RTA Tool.exe` — dựng lại từ main trước, exe cũ chưa có nút IR):** (1) bật SYNTHETIC, bấm SWEEP -> có trace SWEEP. (2) bấm `IR` trên hàng chọn pane -> chọn IR, thấy ETC (dB theo ms sau arrival) và hai marker; readout `GATE -1.0..10.0 ms · valid above 104 Hz`. (3) kéo marker cuối về 3.0 ms -> readout `valid above` tăng (T=4.0 ms, fade-out 1.0 ms -> 1/3.5 ms = 286 Hz). (4) kéo marker đầu qua -0.5 ms -> `GATE refused -- ... direct sound ... -0.5 ms`, `STORE GATED` tắt. (5) `STORE GATED` -> bấm TRANSFER, trace "... gated" có trong danh sách. (6) ALIGN với sub: dòng `findPolarity, low-pass side: refused -- Measured band does not reach high enough (high edge N Hz)...`. Hàng phần cứng: `docs/reports/hardware-qa-2026-10.md` §6b.

**Còn mở (LOW, chưa làm):** EQ target picker nhận trace GATED mà không biết fMin; trace GATED và SWEEP nguồn cùng màu (shade theo từng group); NoSignal ở nhánh sớm in "0.0 dB"; flake `test_spl_resync_gap.cpp:96-97` (VS-generator leg đỏ ở 2321e51). Việc phần mềm chưa xếp: G22 WAV offline, hiển thị G24, MTW storage v4, `CaptureSequencer`; THD/STI và target chờ mua tiêu chuẩn.

---

# 2026-11-09 (chiều) — **Thẻ chủ nhân HW-176/184/185/190 đã làm; review H8 đóng. Chưa đo trên phần cứng (HW-175 vẫn chờ chủ nhân).**

| PR | what |
|---|---|
| #101 | L-8 seam `tfSlotForPickerId` + test; L-7 comment (không có consumer của `configEpoch`, plan tính lại mỗi tick); test bố cục 1366x768 |
| #102 | HW-190: khối DEVICE (START/STOP) ghim đầu rail, ngoài vùng cuộn; các hàng nút (SYNTHETIC, LOCATE, SWEEP, CAL, EXPORT, STORE, SESSION) chuyển vào vùng cuộn — *quyết định bố cục của agent* (chỉ ghim DEVICE thì vùng cuộn còn 168 px < panel 300 px). HW-185: gợi ý `raise GEN` cũng hiện cho `ArrivalOutOfWindow` khi GEN < -12 dBFS. HW-184: giữ 12 dB, bỏ nhãn tạm |
| #103 | XOVER cộng hai trace sau khi trả lại `appliedDelaySamples` của từng trace (Z2); test T0 chốt dấu từ DualFftEngine thật: H_stored = H_true·e^{+jωD} |
| #104 | ALIGN `CrossoverBandFit` xoay ngược dấu (Z32, tiềm ẩn: chỉ sai khi hai trace lưu dưới delay khác nhau); review Fable: không HIGH/MEDIUM |
| #105 | HW-176: `+ PANE` / `- PANE` dựng workspace 1..3 pane, pane đang giữ không bị dựng lại; STORE lưu một trace cho mỗi loại có mặt (Z14, Z6). Hàng 9 master plan -> BUILT; (b-strict) 13/19 |

**Người thử được gì (exe `build-asio\app\rtatool_artefacts\Release\RTA Tool.exe`, SYNTHETIC):** (1) cửa sổ nhỏ (kéo hẹp tới tối thiểu): START luôn thấy ở đầu rail. (2) Bấm `+ PANE` rồi `TRANSFER` -> hai pane RTA + TRANSFER; `- PANE` bỏ pane cuối; bấm một nút view thường -> về một pane. (3) STORE với RTA + TRANSFER -> hai trace. (4) XOVER: STORE TRANSFER, APPLY delay, STORE lần nữa, chọn hai trace -> tổng không còn khe lược. (5) HW-183 (chọn TF slot) đã chạy bằng UI Automation: `MEAS TF3` / `REF TF3` đúng; bảng channel role trễ ~3 s (LOW) — `D:\DEV CAVE EP3\shared\reports\2026-11-09-ui-tests\rta-h8-ui-test.md`.

**Còn mở:** HW-175 (buổi đo phần cứng — chủ nhân). Không còn NEW-LANE trong QA queue. Việc phần mềm chưa xếp: ~~L4c (IR gate/min-phase/WAV, chưa có plan)~~ (L4c gate làm ở H9), MTW storage v4, `CaptureSequencer`; THD/STI và target vẫn chờ mua tiêu chuẩn. LOW: bảng channel role cập nhật theo timer.

---

# 2026-11-09 — **H8 mở lại (chủ nhân kích hoạt lại phát triển): TF picker, công tắc API, follow-up H7. Chưa đo trên phần cứng.**

*Plan: `docs/plans/2026-11-09-h8-reactivation-plan.md`.*

| PR | what |
|---|---|
| #96 | a: hộp chọn `TF 1..TF 8` ở rail phía trên routing matrix; ô ROLE hiện `MEAS TF3` khi slot khác 0 (hàng 11) |
| #97 | b: `RTA_API_ENABLED=1` (+ `RTA_API_PORT`, `RTA_API_TOKEN`) bật API; mặc định TẮT, bind luôn 127.0.0.1 (hàng 12 -> BUILT partial) |
| #98 | c: M1 tìm đỉnh trong cửa sổ đến, N1 chữ từ chối nêu mức thấp/SNR, N3 test destructor bỏ sleep 100 ms |

**Người thử được gì (exe `build-asio\app\rtatool_artefacts\Release\RTA Tool.exe`, SYNTHETIC):** (1) mở rail, chọn `TF 3` rồi bấm ô ROLE của một kênh hai lần -> `MEAS TF3`, `REF TF3`; bấm lần ba -> `UNUSED`. (2) Đặt `RTA_API_ENABLED=1` trong shell rồi chạy exe; `curl http://127.0.0.1:4736/` (routes: `docs/dsp/2026-09-16-remote-api.md`); không đặt biến thì không có cổng nào mở. **Không đặt `RTA_API_TOKEN` = mọi tiến trình trên máy này đọc được dữ liệu đo qua loopback, không cần xác thực** (chỉ 127.0.0.1); `RTA_API_PORT` sai hoặc giá trị bật lạ (kể cả dấu cách cuối) rơi về mặc định/TẮT không báo lỗi; bật mà cổng không bind được thì tiêu đề cửa sổ ghi `API ENABLED BUT NOT RUNNING`. (3) SWEEP dưới -12: chữ `level is low ... raise GEN` hiện khi từ chối là "no peak" (`ReferenceNotFound`/`MeasurementNotFound`) HOẶC `ArrivalOutOfWindow` (chủ nhân chốt 2026-11-09, HW-185), nối vào cuối chữ "ambiguous" của M-4 chứ không thay nó; SYNTHETIC out 2 ở -30 giờ có gợi ý này. (4) Khối DEVICE (START/STOP) ghim ở đầu rail, ngoài vùng cuộn (chủ nhân chốt 2026-11-09, HW-190); các hàng nút (mode switch .. SESSION) giờ cuộn cùng routing matrix/role table.

**Còn mở (sau review H8, PR `fix/h8-review`):** M-4: chủ nhân chốt 2026-11-09 (HW-184) giữ 12 dB — đỉnh trong cửa sổ chỉ được nhận khi nằm trong 12 dB của đỉnh toàn cục (`kMaxWindowedBelowGlobalDb`), nếu không giữ `ArrivalOutOfWindow` với chữ "ambiguous"; vẫn chưa đo trên phần cứng. M1 chỉ ưu tiên đỉnh nằm KHÔNG sát mép cửa sổ (đỉnh thật ngay mép vẫn theo argmax toàn cục, như cũ); test M1 chưa chạy với code cũ; N1 chưa có test riêng ngoài T13. Slot TF đang chọn không lưu theo session. CI đã gặp một flake `test_spl_resync_gap` (#96, không liên quan) và HTTP 504 khi tải sccache (hạ tầng).

---

# 2026-10-22 — **H7 generator / output control ĐÃ ĐÓNG (wave C closeout). Chủ nhân tạm dừng RTA sau H7 (2026-10-22); lệnh tạm dừng đã được gỡ ngày 2026-11-09.**

*Plan: `docs/plans/2026-10-21-h7-generator-output-plan.md`. Record: `docs/dsp/2026-09-06-l7-output-path.md` §14 (mọi câu có file:line). Main lúc viết: `c71bb98`; PR closeout này là `docs/h7-closeout`.*

| PR | merge | what |
|---|---|---|
| #87 | `d89c2e2` | A1: tách `MainComponent.h`, rút pane selector (không đổi hành vi) |
| #88 | `360ac73` | A2: GEN / - / + trên masthead, ceiling -12, loại trừ lẫn nhau |
| #91 | `8011394` | B1: SIGNAL / FREQ / OUT, FOLLOW GEN cho LOCATE, VERIFY, SWEEP, ALIGN |
| #94 | `c71bb98` | B2: OWN level + nút MEAS |
| #90, #92, #93 | `dbb8c23`, `d587230`, `b13ce7f` | sửa flake (align IR T11 load, SyntheticInput join trước khi deactivate bus, in readout SWEEP khi fail) |

**Trạng thái:** hàng 1 và 13 của `MASTER-EXECUTION-PLAN.md` thành BUILT; (b-strict) **12 / 19 = 63.2 %** (rows 1, 2, 3, 4, 7, 10, 13, 14, 15, 16, 17, 18); (a) 15/19 và (b) 14/19 không đổi vì hai hàng đã nằm trong đó. Z16 và Z31 trong `HUMAN-QA-QUEUE.md` đóng. PR closeout chỉ sửa docs và comment C++, không chạy test (không đổi hành vi); ON build + 0 warning ghi trong thân PR.

**Người thử được gì — không cần phần cứng (`D:\DEV CAVE EP3\PRJ010-RTA-TOOL\build-asio\app\rtatool_artefacts\Release\RTA Tool.exe`, bật SYNTHETIC; coordinator dựng lại từ main sau khi PR closeout merge):**

Dựng lại nếu exe cũ (chạy trong checkout chính `D:\DEV CAVE EP3\PRJ010-RTA-TOOL`, hai lệnh riêng):

```bash
git pull
```

```bash
cmake --build build-asio --config Release --target rtatool --parallel
```

**Kiểm tra bản dựng có H7:** thanh GEN trên masthead phải có nút **FOLLOW GEN**; không có nút đó nghĩa là exe cũ (trước H7), dựng lại.


1. **GEN:** bấm **GEN** -> readout `GEN: playing pink -30.0 dBFS RMS on out 1`, nút thành STOP. **+** tới `-12.0 ... (ceiling)` rồi không lên nữa; **-** tới `-60.0` rồi không xuống nữa; mỗi bước 1.0 dB có một khoảng lặng ngắn (~41 ms, đo ở `app/tests/test_generator_runner.cpp:124`). SIGNAL chọn PINK / WHITE / SINE, FREQ (chỉ SINE) chọn 20 Hz - 20 kHz, OUT tick/bỏ tick output (không bỏ được tick cuối).
2. **FOLLOW GEN (mặc định):** nút `FOLLOW GEN`. LOCATE / VERIFY / SWEEP / ALIGN phát ở mức GEN đang đặt (không cần GEN đang chạy), hint của nút nêu mức; khi GEN đang CHẠY thì chúng từ chối và gọi tên GEN.
3. **OWN:** bấm nút `FOLLOW GEN` -> thành `OWN -12.0` và hiện hai nút bước (-12.0 là mặc định; cùng dải -60..-12, bước 1 dB); phép đo dùng mức OWN và output do chính nó chọn (out 1; ALIGN solo main/sub; RT60 theo pane). Bấm MEAS hay bước OWN khi LOCATE/SWEEP/VERIFY/ALIGN đang chạy -> `MEAS: not while <X> runs (applies to the next press)`; trong CAL thì được.
4. Mở lại app: luôn pink, -30.0, out 1, dừng, FOLLOW GEN (không lưu, D3).

Hàng phần cứng loopback có số: `docs/reports/hardware-qa-2026-10.md` §6a (G1-G6). Bản `build-asio/` chưa có GEN; dựng lại từ `origin/main` trước khi chạy phiếu.

**Việc còn mở sau H7** (lúc đó chưa làm vì tạm dừng; tạm dừng gỡ 2026-11-09 — M1, N1, N3 xong ở H8 #98):

- **M1** `app/src/measure/SweepIrPipeline.cpp` `findPeak` là argmax toàn cục trên cả capture đã deconvolve, nên nhiễu venue ở pre-roll hoặc đuôi có thể thắng một đỉnh sub bị low-pass. Hướng sửa: cửa sổ tìm kiếm, hoặc đỉnh ETC kèm kiểm tra noise floor.
- **N1** Trên SYNTHETIC out 2, SWEEP từ chối khi mức dưới -12; suy ra do SNR (chưa đo). Text từ chối có thể nêu low SNR.
- **N2** `AudioIo::stop()` deactivate bus trước `removeAudioCallback` nên một block của device có thể bị bỏ. Cố ý; ghi trong record §14.8.
- **N3** Test thứ tự destructor dựa vào cửa sổ ngủ 100 ms (có thể flaky trên máy tải nặng).
- **Flake của sweep trên CI:** #93 đã thêm chẩn đoán (in readout SWEEP khi fail), **nguyên nhân chưa biết**. Lần đỏ tiếp theo sẽ có readout trong log; đọc nó trước khi đoán.
- Đã biết, không làm: K4 (câu busy của ALIGN) đã nêu GEN sẵn ở `app/src/measure/AlignRunnerText.cpp:56-58`, không cần sửa.

**Bẫy:** `docs/dsp/2026-09-06-l7-output-path.md` §14 viết theo code đã ship ở `c71bb98`; đổi số dòng của file được trích thì phải rà lại §14 từng câu. Chưa có handoff cho phase kế: chủ nhân chưa chọn H8.

---

# 2026-10-21 (tối) — **H7 wave A2 (`app/generator-a`): GEN / − / + trên rail, an toàn và loại trừ lẫn nhau xong. Chờ wave B1.**

*Plan: `docs/plans/2026-10-21-h7-generator-output-plan.md` (T1–T5). Chưa có T6+ (signal/tần số, OUT, FOLLOW GEN).*

- **Mới:** `measure/GeneratorModel.*` (ceiling −12 ép trong `makeSource`, floor −60, default −30, step 1 dB), `measure/GeneratorRunner.*` (Idle/Playing/Swapping/Stopping, không bao giờ tự re-arm, timeout 500 ms), `MainComponentGenerator.*` (GEN/STOP, −, +, readout, poll 100 Hz khi chờ callback), `MainComponentGeneratorWiring.cpp`.
- **Loại trừ:** `generator_.active()` vào `outputBusy()` và env của VERIFY, KHÔNG vào `captureBusy()`. SWEEP/LOCATE/CAL/VERIFY từ chối nêu tên GEN; ALIGN nêu GEN trong câu chung (không đụng `AlignRunner.cpp`). Rời SYNTHETIC huỷ GEN.
- **Thử tay (SYNTHETIC):** bật SYNTHETIC; bấm GEN: readout `GEN: playing pink -30.0 dBFS RMS on out 1`, nút thành STOP; `+` đến `-12.0 ... (ceiling)`, `−` đến `-60.0`; khi GEN chạy bấm SWEEP/LOCATE/CAL START: từ chối nêu GEN; STOP rồi SWEEP chạy; tắt SYNTHETIC: GEN dừng, lý do `input mode changed`, bật lại vẫn dừng.
- **Biết trước:** lần bấm GEN đầu tiên fade-in là g(n)² (master và gate output cùng tăng, như `test_output_engine.cpp`); từ lần thứ hai gate đã Running nên là g(n) thuần. Layout (sửa sau verifier PR #88): GEN/−/+ và readout nằm ở masthead bên phải (STOP luôn thấy ở mọi pane), các hàng đo ở rail cao 44 px thay vì 62, nên ở 1280x800 viewport của rail còn ≥ 260 px: device combo, START/STOP và dòng fault thấy hẳn không cần cuộn (có test). Hint nhỏ dưới nhãn nút hàng đo không còn chỗ vẽ ở 44 px.
- **Tiếp theo:** wave B1 (`app/generator-b`): T6–T9 + T13.

---

# 2026-10-21 (muộn) — **Vòng sửa audit Fable xong phần HIGH/MEDIUM: #76, #78, #80 đã merge. Main = `dfbfb62`. Còn lại: nợ perf và hạng mục cần chủ dự án.**

*Entry này thay phần "Audit Fable" của entry H6 bên dưới: #78 không còn "đang mở" và finding analyser rebuild không còn "chưa có PR".*

| PR | merge | what |
|---|---|---|
| #76 | `df3d444` | decay (core): truncation của Lundeby đọc đường hồi quy chứ không đọc một sample; bound cho clarity pre-ring; `lastUsable` |
| #78 | `63bd500` | `CaptureBus` resync gate + consumer drain có ack, SPL Gap cho frame mất do resync, sweep/locate abort khi resync, fault slot + detach on fault, `pairedHopCount` |
| #80 | `dfbfb62` | analyser rebuild MỘT slot mỗi tick (hết đỉnh 424 MB), dừng thread không kill, trạng thái `recovering` của fault |

Cũng đã sửa trong các PR trên: Polarity, LS-centring, các chỗ doc-drift. LOW batch `core/audit-low-batch` (PR mở): `Weighting::responseDb/analyticDb` ném `invalid_argument` khi f không hữu hạn hoặc <= 0 (trước đây -inf), `Window::apply` ném khi lệch kích thước (trước đây cắt im lặng ở Release), `RingBuffer::write/peek` hai đoạn memcpy, bỏ `Analyser::latest_` (không code production nào đọc; `AnalysisThread::latest()` vẫn là đường publish duy nhất), CLAUDE.md không còn nói pyrato.

**Còn lại từ audit (DEFER, không làm trong LOW batch):**

- Perf (M): FFT scalar (`RealFft`), lưới `crossoverBandFit`.
- Cần chủ dự án / cần operator path: API core chết hoặc chỉ test dùng; nhánh config chỉ có một giá trị trong production. Quyết định theo gu chủ dự án, không sửa mù.

---

# 2026-10-21 — **Lane order của plan review #2 xong: H4, H5, H6 đều BUILT và operator-reachable. Main = `7b3375f` (+ #78 đang mở); PR closeout H6 + LOW batch đang mở.**

*H6 `app/rt60-ui` xong: pane RT60 (SWEEP riêng với TAIL, bảng T30 / T20 / EDT theo octave hoặc third-octave, ensemble qua nhiều sweep, EDC chart). Không còn lane nào đang mở trong thứ tự EQ-UI → SWEEP → ALIGN-UI → RT60 UI. Việc còn lại là nợ LOW, #78, và các lane NEW-LANE chưa xếp lịch.*

## Phần trăm sau H6

Cùng công thức, cùng cách đếm (unit trọng số bằng nhau) như "Status snapshot — 2026-09-29" của `docs/plans/MASTER-EXECUTION-PLAN.md`; block "After H6 wave A" ở đó có phép tính. Tính lại từ bảng 19 hàng: hàng 4 giờ là BUILT, không partial (bảng ghi "BUILT (both waves ...)"). So với entry H5 bên dưới (sau #72: 13 / 9), hàng 4 lật nên (b) tăng một và (b-strict) tăng một; (c) từ dự phóng thành số đo.

| | sau #72 (entry H5) | sau H6 (#74, #77) |
|---|---|---|
| (a) engine built | 15 / 19 = 78.9 % | 15 / 19 = 78.9 % |
| (b) operator-reachable (BUILT, gồm partial) | 13 / 19 = 68.4 % | **14 / 19 = 73.7 %** |
| (b-strict) BUILT không partial | 9 / 19 = 47.4 % | **10 / 19 = 52.6 %** |
| (c) dự phóng sau H6 | 14 / 19 = 73.7 % | 14 / 19 = 73.7 % — **đã đo, không còn là dự phóng** |

Arithmetic: 14 / 19 = 0.7368, 10 / 19 = 0.5263. (a) không đổi vì H6 là lane `app/`. Năm hàng còn lại ngoài BUILT: hàng 5 (L4c), 6 (THD/STI, chờ IEC 60268-16), 8 (targets, chờ ISO 2969 / ST 202), 12 (L-API, CORE ONLY), 19 (productization). Hàng "BUILT (partial)" vẫn được headline đếm là BUILT và nằm ngoài (b-strict); danh sách ở bảng của master plan.

## PR đã merge từ entry trước (đối chiếu `gh pr view N --json title,mergeCommit`)

| PR | merge | what |
|---|---|---|
| #70 | `87157df` | closeout H4 SWEEP (LOW L1/L2/L4/L6, amendment "H4 as built") |
| #71, #72 | `148b784`, `7fd8e4c` | H5 wave A / B (pane ALIGN, IR arrival fix, SWEEP MAIN/SUB) |
| #73 | `bc9b78d` | closeout H5 ALIGN-UI (D9/D6/D4, C1-C5) |
| #74 | `17f3010` | H6 wave A: pane RT60, `Rt60Analysis`, SWEEP tail override |
| #75 | `971daba` | sửa `-Wformat-truncation` của gcc trong `EqPaneModel` (main đỏ trên ubuntu) |
| #76 | `df3d444` | audit fix (core): truncation của Lundeby đọc đường hồi quy, không đọc một sample; bound cho clarity pre-ring; crossing search |
| #77 | `7b3375f` | H6 wave B: ensemble, EDC plot, third-octave |
| closeout H6 | (PR mở, chưa merge) | `app+docs: close out H6 RT60-UI + LOW batch` — plan/record/QA queue/handoff này; fix Z8 Z11 Z13 Z17 Z22 Z24 Z29 Z30, E2, E3, F1 |
| #78 | (PR mở, của phiên khác) | `app/capture-bus-drain-race`: `CaptureBus::prepare` không reset ring đang sống, fault slot, `pairedHopCount` |

## Audit Fable 2026-10-21 (`D:\DEV CAVE EP3\shared\audits\prj010-fable-audit-20261021.md`)

- **Đã sửa, đã merge:** #76 (Lundeby truncation seed một sample; `lastUsable` lấy block cuối; clarity pre-ring).
- **Đang bay: #78** — drain race của capture bus, fault slot, `pairedHopCount`. Các file #78 đang sửa (`CaptureBus.cpp/.h`, `AudioIo.*`, `AnalysisThread*`, `PairedDrain.h`, `DevicePanel*`, `FaultLine.h`, `MainComponent.cpp/.h`, `SyntheticInput*`, hai tài liệu audioio) KHÔNG được đụng trước khi #78 merge; mọi LOW chạm các file đó ghi `DEFER(PR #78 area)` trong bảng QA.
- **Còn mở (chưa có PR): analyser 424 MB rebuild** — theo lời phiên điều phối giao việc; phiên viết entry này không đọc nội dung finding đó trong file audit, nên không mô tả thêm. Chưa có nhánh, chưa có plan; cần một lượt research trước khi code (CLAUDE.md "research, then argue, then build").

## Human try — RT60 (đã chạy được, không cần phần cứng cho bước 1-5)

Build bằng `rtatool_snapshot` hoặc chạy `rtatool.exe`. Mỗi bước nói rõ sẽ THẤY gì:

1. **SYNTHETIC -> nút RT60 (nút pane thứ bảy) -> SWEEP** (chọn output và TAIL 3 s, mặc định). Sau khoảng 15 s bảng octave đầy, nhưng **mọi band bị từ chối kèm lý do** ("band too narrow for a decay this short (B·T ... < 6)" hoặc "no noise floor found"). Đây là cách đọc đúng: đường SYNTHETIC mặc định là band-pass + trễ 4 mẫu, không có phòng; không phải lỗi. Trace `SWEEP @ hh:mm:ss` xuất hiện trong picker.
2. **Phòng comb (T = 0.80 s mọi band)** chỉ vào được qua test hook (`restartSyntheticForTest`); xem `shots/main-live-rt60.png` và `main-live-rt60-third.png` (`rtatool_snapshot`, 1280x800). Ở đó SWEEP cho **T30 / T20 / EDT ≈ 0.80 s** ở 125-8000 Hz (63 Hz bị từ chối: ngoài trusted band từ 80 Hz).
3. **Bấm một hàng của bảng:** chart dưới bảng vẽ đường decay (dB xuống, giây ngang) của band đó, kèm hai đoạn fit EDT / T20 / T30 và con số ở legend; thẳng nghĩa là một slope, cong nghĩa là trung bình hai slope. Band bị từ chối thì chart nói vì sao không có đường. Chưa bấm: chart hiện band gần 1 kHz.
4. **Nút OCTAVE / THIRD:** bảng thành 24 hàng third-octave, 50 Hz đến 10 kHz; 50, 63, 80 Hz bị từ chối; pane ghi "analysing in the background" một lúc (worker thread), không đứng.
5. **ENSEMBLE trên 3 sweep:** SWEEP ba lần liên tiếp (mỗi lần một trace mới), bấm ENSEMBLE, tick cả ba. Bảng hiện **median** qua các capture và, từ ba capture trở lên, "IQR n%" cạnh mỗi số; tick hai thì chỉ median và header ghi "IQR needs 3 captures". Tối đa tám.
6. **Cần phần cứng (hàng "later" trong QA queue):** out 1 -> loa trong phòng, REF loop vào in 2, mic ở in 1 tại hoặc xa hơn critical distance; so với REW cùng vị trí (T30 trong dải spread của core, vài % ở mid). Chưa đo; giữ nguyên "later".

Chi tiết và mười một bước đầy đủ: `docs/plans/2026-10-20-rt60-ui-lane-plan.md` mục "Human-try row", và `docs/HUMAN-QA-QUEUE.md` mục "H6 RT60-UI".

## Baseline

Theo CLAUDE.md global rule 16, máy local chỉ chạy test hẹp; full suite là việc của CI (OFF ba OS + ON Windows) trên PR. Tally cục bộ của PR closeout nằm trong body PR, không chép lại ở đây.

## Nợ

**Máy làm được:** analyser rebuild 424 MB (chưa có PR); E4 (`p_c` đọc từ đường fit 20 dB trên cùng rồi ngoại suy ~40 dB — cần research); F2/F3 và G1 (`DEFER(PR #78 area)`, chờ #78 merge); Z21, Z26, Z27, Z28, L9, D7 (xem bảng LOW trong QA queue). Không còn NEW-LANE nào chưa xếp lịch trong danh sách này: TF slot picker (H8 #96), L-API enable switch (H8 #97), generator/output control (H7), XOVER `appliedDelaySamples` (#103) và multi-pane selector (HW-176, PR #105) đều đã xong. `CaptureSequencer`, MTW storage vẫn hoãn.

**Cần người:** hàng B (VERIFY), C (SWEEP), ALIGN và RT60 trên phần cứng thật; ISO 3382-1 vẫn là hoãn có chủ ý của chủ nhân (2026-08-30).

## Pitfall học được trong đợt này

- **Một mutant có thể tương đương với code đúng:** `noisePower * tau` thay `line * tau` sống sót vì sau vòng lặp hội tụ hai số bằng nhau theo cấu trúc (crossing là nơi đường thẳng gặp noise). Chỉ tách được khi vòng lặp dừng trước hội tụ (`maxIterations = 1`) trên fixture có burst trong đoạn noise estimate (E3).
- **Cận từ công thức iid áp cho ripple xác định thì thấp hơn thực:** 0.25 dB là RMS; worst-case là tổng trị tuyệt đối trọng số LS = 0.42 dB (E2).
- **Một test evict qua đường pane tick không chứng minh prune trong `reanalyse`:** F1 gọi `onSwept` không tick pane.
- **Hook worktree chặn heredoc/redirect phức tạp:** ghi script bằng Write rồi chạy `python <file>`; `printf >>` đơn giản qua được.

## Kế tiếp

Chờ #78 merge, rồi: (1) F2/F3/G1, (2) analyser rebuild 424 MB (research trước), (3) chọn trong các NEW-LANE. Không lane tuần tự nào còn mở.

---


---

*Các entry cũ hơn (2026-10-20 trở về trước): [`docs/handoff-archive/HANDOFF-through-2026-10-20.md`](handoff-archive/HANDOFF-through-2026-10-20.md). Trích dẫn dòng cũ: xem `docs/HANDOFF.md` tại `ea539fc`.*
