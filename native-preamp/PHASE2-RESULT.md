# Native Preamp — Phase 2 Result

**Date:** 2026-06-17
**Branch:** `tooling/bela-rt-diagnostics`
**Plan:** `docs/superpowers/plans/2026-06-17-native-preamp-phase2.md`

## What was built
The time-based FX, added one at a time (add-and-measure), each re-soaked at p16. Plus a
cross-cutting refactor: the engine (`InputCore`) is now **platform-agnostic** (no `<Bela.h>`,
single `process(const float* const* in, float* const* out, unsigned frames)` entry point) so it
can later be wrapped in a desktop JUCE host (no-hardware demo) for ~free. All FX DSP reused/vendored.

## Per-stage soak results (150 s each @ 44100 Hz, Bela `underrunCount`)

| Stage added | commit | p16 /s | p32 /s |
|---|---|---|---|
| (Phase 1 full dry graph) | 9462496 | 0.000 | 0.000 |
| engine refactor (agnostic, no Bela.h) | ea692ed | 0.000 | 0.000 |
| + Siren (generator) | 07a5490 | 0.000 | 0.000 |
| + Graindr (granular) | 0a3dbc9 | 0.000 | 0.000 |
| + Dubwize (echo, delay line) | 1abb8a0 | 0.000 | 0.000 |
| + **Freeverb (reverb tank ~104 KB)** — key cache test | c37889b | **0.000** | 0.000 |
| + SampleTower (sampler, iso VST loading) | 1ba7452 | 0.000 | 0.000 |

**The full native graph — every dry-critical processor + every time-FX — runs at p16 (0.33 ms)
with zero underruns.** The reverb tank (the FX most expected to cause AM62 shared-cache/bus
pressure) held clean. Reference: sushi can't run below p32 and glitches ~1.2/s there.

## Honest caveat — the sampler was measured IDLE
SampleTower's loading is iso to the VST (reads `$HOME/SampleTower/samples_config.json`, decodes
via the vendored `st::decodeAudioFile`, `loadSlot`s 11 slots). But the device's config has **11
empty slots** (`"path": ""`) → **0 samples loaded**. So the soak measured an idle sampler: neither
its loaded-sample memory footprint nor its active-voice render cost was exercised. The sampler is
the heaviest-MEMORY FX, so this is the one cache-pressure question Phase 2 did **not** fully close.

**Follow-up to close it:** load real samples into slots (upload via the webapp, or stage a few
WAVs + a non-empty `samples_config.json` on the device) AND trigger voices (`noteOn`), then
re-soak at p16. Until then, the "full system at p16" claim excludes a loaded+playing sampler.

## Verdict: **GO** to Phase 3 (with the sampler re-soak as a tracked follow-up)
The architecture is validated end to end: the entire preamp graph — reused DSP, lean native,
cache-resident — sustains p16 with zero underruns, where sushi cannot run below p32. The platform
boundary is in place for a future JUCE demo. Remaining:
- **Follow-up:** loaded+playing-sampler re-soak at p16.
- **Phase 3:** gRPC control server (core 0, lock-free param queue to RT thread, links the device's
  `libgrpc++.so.1.51`) + a flat `setParam(id, val)` surface + webapp adaptation — to make the
  native preamp actually controllable like the sushi build is.
- **Phase 4:** hardware/pot integration (pot-takeover spec); audio A/B vs sushi for fidelity parity.
