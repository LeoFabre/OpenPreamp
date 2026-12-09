# Knob status LED — RGB 3 mm part options

Status indicator next to each **gain / booth knob** (input_strip D1, fx_returns D1, vu_strip D37).
Placed top-left of the knob, identical across all strips.

## Requirement

| Spec | Value | Why |
|---|---|---|
| Package | **3 mm** THT (T-1) | 5 mm RGB (Ø8.3 mm footprint) overlapped the 15 mm knob cap; 3 mm clears it & fits vu |
| Leads | **4** (R / G / B + common) | RGB |
| Common | **Common CATHODE** | matches the MAX7219 scheme (DIG lines = cathode sink) and the schematic symbol `Device:LED_RGBK` — a common-anode part would need the mother scheme inverted |
| Mount | radial through-hole | daughter boards are THT |

Current KiCad footprint: **`nexus:LED_RGB_3mm`** (`hardware/common/kicad/footprints/nexus.pretty/LED_RGB_3mm.kicad_mod`).
⚠️ **Generic placeholder**: 4 inline pads @1.27 mm, pad numbering `1=R 2=G 3=B 4=K`, **no 3D model**.
Adjust it once a real part is chosen (pad order, pitch, STEP).

## Options

| Ref | Mfr | Package | Common | Notes | Link |
|---|---|---|---|---|---|
| **LED-Q760RGB4D** ⭐ | LC-LED | 3 mm, 4-pin | **Cathode** | Best match (3 mm + common cathode). Datasheet not pulled (site cert issue) — confirm pinout + pitch. | [lc-led.com](https://www.lc-led.com/View/itemNumber/289) |
| EM-LEDLI-0005-DI | Envistia (generic) | 3 mm nipple, 4-pin | Anode | Widely available. Pinout **R–common–G–B** (common = pin 2, longest lead). Common ANODE → would need schematic/mother rework. | [envistiamall.com](https://envistiamall.com/blogs/learn/3mm-4-pin-common-anode-diffused-nipple-package-rgb-led-user-guide) |
| WP154A4SUREQBFZGC | Kingbright | **5 mm** (T-1¾), 4-pin | Cathode | Well-documented, in stock — but 5 mm is the size we rejected. Reference only. | [digikey](https://www.digikey.com/en/products/detail/kingbright/WP154A4SUREQBFZGC/3084119) |

⭐ = recommended.

## Notes / gotchas

- **Common anode vs cathode**: 3 mm 4-pin RGB is niche and mostly **common anode**. Common-cathode 3 mm
  (like LED-Q760RGB4D) exists but is harder to source. If only common-anode is available, we invert the
  status-LED wiring on the mother (common → source line, R/G/B → sink lines) instead of the current
  common-cathode scheme.
- **Pinout order**: real 3 mm RGB usually run **R – common – G – B** (common in position 2), *not* the
  R/G/B/K order of the generic footprint. The footprint pad numbers must be re-mapped to whatever the
  chosen part's datasheet shows so the schematic nets land on the right leads.
- **Lead pitch**: verify (the generic footprint assumes 1.27 mm inline). Some parts use ~1.0 mm or a
  staggered pattern.

## TODO once a part is picked

1. Confirm **common cathode**, **pinout order**, **lead pitch**, **body Ø** from the datasheet.
2. Update `nexus:LED_RGB_3mm.kicad_mod`: pad order + pitch to match.
3. Attach the vendor **STEP** (drop it in `hardware/common/kicad/3dmodels/`, reference `${KIPRJMOD}/../../../common/kicad/3dmodels/…`, like the pot/toggle).
4. Re-check `Device:LED_RGBK` pin↔pad mapping (R/G/B/K) vs the real leads.
