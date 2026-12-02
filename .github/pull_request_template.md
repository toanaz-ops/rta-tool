<!-- Title: <lane>: <what> — e.g. "L7-EQ: Tasks E/F/G — EqSession, trust mask, EqVerify" -->

## What / why
One paragraph. Link the decision record (`docs/dsp/...`) and plan (`docs/plans/...`) this implements.

## Measured, not copied
Paste the exact commands and tallies. Numbers are a snapshot at the commit named.

```
commit: <sha>
ctest --test-dir build-<x> -C Release          (RTA_BUILD_APP=OFF, local) -> N/N, 0 failed
CI ci.yml "Test" step                          (RTA_BUILD_APP=OFF)        -> N/N, 0 failed (gcc/AppleClang/MSVC)
CI ci-app-on.yml "Test" step                   (RTA_BUILD_APP=ON)         -> N/N, 0 failed (windows-latest)
CI "Warnings" step, pattern `warning( [A-Z]+[0-9]+)?:` -> 0 (ubuntu) / 0 (macos) / 0 (windows OFF) / 0 (windows ON)
```

## Guards still guard
For each guard test the change could touch: the mutation that made it RED, the red line, then GREEN after revert.

## Deviations from the plan / record
List each one and why. "None" is an acceptable answer only if true.

## Owner decisions this PR does NOT make
Reference the internal owner-question queue items; defaults chosen are named, not silent.

## Docs
- [ ] internal handoff updated (it lives outside this public repository)
- [ ] roadmap row in `docs/plans/MASTER-EXECUTION-PLAN.md` updated if a phase/wave changed state
- [ ] internal memory lesson written if one was paid for (outside this public repository)
