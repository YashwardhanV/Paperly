# ADR 0001 · Renderer for the new chrome

- **Status:** Accepted · U0 · 20 December 2026
- **Decides:** what `Canvas` (`src/win/canvas.h/.cpp`) draws with when `chrome=new`
- **Inputs:** [UI-REBUILD.md, Phase U0](../UI-REBUILD.md#phase-u0--foundations), [Architecture §03 and §06](../../Paperly-Architecture.md)

## Context

The rebuilt chrome needs rounded rows, cards, buttons and focus rings, plus stroke icons at 16 and 20 DIP. GDI `RoundRect` and polylines are not anti-aliased, so corners and diagonal icon strokes look jagged. §03 says Direct2D stays optional and must start lazily, with a plain-paint path for render failures and remote sessions. The §06 gate allows at most 50 MiB private working set for a normal note at idle, and U0 asks for at least 4 MiB of headroom after the choice. Phase 8 measured about 3.3 MiB, so memory headroom is not the problem. The cost to watch is what each option adds to startup, to the first Quick Note, and to every frame.

## Options measured

All four sit behind the same `Canvas` interface, so the probe draws the same frame with each one.

| Option | Shapes and icons | Text | Loads |
|---|---|---|---|
| GDI (fallback) | `RoundRect`, paths stroked with a round geometric pen, no anti-aliasing | `DrawTextW` | Nothing new |
| GDI+ | Flat API, anti-aliased paths, half-pixel offset | `DrawTextW` on the GDI+ DC, the same ClearType as the rest of the app | `gdiplus.dll`, on first use |
| Direct2D DC target + DirectWrite | Anti-aliased geometry on a hardware DC render target | DirectWrite with ellipsis trimming | `d2d1.dll`, `dwrite.dll`, D3D and the GPU driver, on first use |
| Direct2D software | The same, with `D2D1_RENDER_TARGET_TYPE_SOFTWARE` | DirectWrite | `d2d1.dll`, `dwrite.dll`, WARP |

## Method

`tests/renderer_spike.py` drives the Release build on the private test desktop with synthetic data. It runs six variants in interleaved rounds, rotating the start each round so no variant always runs first:

- **phase-8 (shipped):** `out/phase-eight-x64/stage/Paperly.exe`.
- **u0 classic:** the U0 build with `chrome=classic`, which draws nothing through Canvas.
- **u0 probe ×4:** the U0 build with the test-only Canvas probe (`PAPERLY_CANVAS_PROBE=1`, `PAPERLY_RENDERER=<option>`).

The probe is a 360 × 124 DIP strip. It holds a search field with an icon, a placeholder and a focus ring, a filled primary button with an icon and a label, all 40 icons at 16 and 20 DIP, and a rounded divider. The window creates it only after the editor accepts input, as the real chrome must.

Each round launches each variant five times on a seeded 64 KiB note. Each launch records:

- launch to the first accepted character;
- the probe's first paint, measured from the moment the restored note became editable;
- three running-instance `WM_HOTKEY` to accepted Quick Note character times;
- 50 forced probe frames.

The fifth launch of each round also idles for 30 s and then samples private working set and private commit.

The private desktop never delivers `WM_PAINT`: the Phase 8 traces show no `TypedPaint`. So probe frames are drawn through `GetDC`. Every renderer does all of its drawing into its back buffer, and only the final copy to the screen is clipped away. Frame times are the app's own microsecond measurements, written to its trace.

`tests/canvas_test.cpp` checks separately that each backend draws the shapes, that 1,000 frames leave GDI and USER object counts flat, and that a failed frame falls back to GDI.

## Results

Run 2 used the Release build at commit `108d91c`, on 20 December 2026. It had 3 interleaved rounds, with 15 launches, 45 Quick Note activations and 765 probe frames for each variant. It ran on Windows 11 build 26300 with an i7-8750H, 8 GB of RAM and UHD 630 graphics, at 96 DPI. The executables were on the E drive (a hard disk) and the profiles on the C drive. The raw data is in `out/ui-u0-evidence/renderer/renderer-spike.json`.

Memory is the median of three 30-second idle samples on the 64 KiB note, with the largest sample in brackets. Startup runs from launch to the first accepted character. First paint is the probe's first frame, timed from the moment the restored note became editable.

| Variant | Private working set MiB | Private commit MiB | Startup ms, median / p95 | First paint ms | Quick Note ms, median / p95 | Frame ms, median / p95 |
|---|---:|---:|---:|---:|---:|---:|
| Phase 8, shipped | 3.59 (3.63) | 4.58 (4.96) | 66.6 / 70.0 | n/a | 5.58 / 18.1 | n/a |
| U0, `chrome=classic` | 3.53 (3.58) | 4.52 (4.79) | 66.7 / 250.7 * | n/a | 5.49 / 17.3 | n/a |
| U0 probe, GDI | 3.93 (3.96) | 4.97 (5.28) | 72.3 / 74.3 | 4.2 | 5.48 / 22.3 | 1.62 / 1.77 |
| **U0 probe, GDI+** | **4.00 (4.02)** | **5.12 (5.13)** | **73.5 / 79.2** | **6.1** | **5.46 / 22.6** | **1.10 / 1.21** |
| U0 probe, Direct2D | 8.44 (8.47) | 10.94 (10.96) | 118.3 / 124.8 | 51.5 | 5.48 / 22.7 | 2.22 / 2.95 |
| U0 probe, Direct2D software | 7.36 (7.57) | 9.80 (10.34) | 99.3 / 123.3 | 31.9 | 5.69 / 21.0 | 1.17 / 1.65 |

\* One of the 15 classic launches took 250.7 ms. With 15 samples, p95 is the slowest one. The same variant measured 73.3 ms in run 1 and 70.8 ms in the final check, and the median matches Phase 8.

**What the numbers say**

- **Memory.** Every option keeps the §06 gate with far more than 4 MiB of headroom; the largest sample was 8.47 MiB against 50. Relative to Phase 8, the private working set grows by 0.41 MiB with GDI+ and by 4.85 MiB with hardware Direct2D. Private commit grows by 0.54 MiB with GDI+ and by 6.36 MiB with Direct2D.
- **First keystroke.** The probe is created from a message posted once the editor accepts input. Its first frame therefore runs before the first queued keystroke. GDI+ starts in about 6 ms, which adds 6.9 ms at the median, most of it the probe window itself: plain GDI adds 5.7 ms. Direct2D delays the first character by 52 ms, and the software target by 33 ms. That is device, factory and DirectWrite start-up.
- **Quick Note.** The medians match for every variant (5.5–5.7 ms). The p95 sits at 21–23 ms with the probe and at 17–18 ms without it, against a 150 ms budget. That gap does not separate the renderers. Run 1 inflated these numbers because the probe repainted synchronously, with a trace write, inside the note switch. The probe now only invalidates, as real chrome will, and run 2 measured that version.
- **Frames.** GDI+ draws the full probe in 1.10 ms. That is faster than GDI, which strokes each icon as a path, and half the time of hardware Direct2D. Direct2D's largest frame was 52 ms, its first one.
- **Repeatability.** Run 1, kept in `out/ui-u0-evidence/renderer-run1/`, gave the same order and close values. GDI+ measured 3.98 MiB, 5.00 MiB, 72.7 ms startup, 6.0 ms first paint and 1.10 ms frames. Direct2D measured 8.38 MiB, 10.83 MiB, 118.8 ms, 53.0 ms and 2.26 ms.
- **Leaks and fallback.** `ui_canvas` drew 1,000 frames with each backend, with flat GDI and USER object counts. A simulated GDI+ failure redrew the same frame at once with GDI.

## Decision

Use **GDI+** for `Canvas` shapes and icons: rounded fills and strokes, focus rings and the stroke icons. Draw text with `DrawTextW` on the GDI+ DC, so chrome text has the same ClearType rendering as Rich Edit and the classic controls. Keep plain GDI as the fallback:

- in remote sessions (`SM_REMOTESESSION`);
- when GDI+ fails to load or start;
- when a draw call fails.

After a failure, the frame is redrawn at once with GDI, and GDI stays in use for the rest of the session.

GDI+ is the cheapest anti-aliased option on every measure that matters here: memory, time to the first keystroke, first paint and frame time. Direct2D's advantages are DirectWrite text and colour emoji. Neither is needed for chrome in U1–U7, and they cost about 5 MiB and 50 ms at startup.

The Direct2D and Direct2D software backends were removed from `canvas.cpp` in the commit after `108d91c`. That commit still has them, and `tests/renderer_spike.py --renderers gdi,gdiplus,d2d,d2d-software` reproduces this table. §03 still lets Direct2D start lazily for paper effects. Nothing in the UI rebuild plans one.

## Consequences

- `gdiplus.dll` loads on the first chrome frame, never at startup, without the GDI+ background thread. The UI thread drives the notification hook. `shutdownRenderers()` unloads it on exit, and it is never unloaded during static destruction.
- With `chrome=classic`, nothing calls `Canvas`. The classic build keeps Phase 8's memory and timings, as shown in the table. Its import table matches the shipped Phase 8 build DLL for DLL (`out/ui-u0-evidence/imports-*.txt`). The measured commit `108d91c` still imported `oleaut32` statically; the next commit loads it together with UIAutomationCore, only when a screen reader may be listening.
- Chrome text cannot show colour emoji. If a later phase needs colour emoji in chrome, measure DirectWrite for text alone against this table first; GDI+ stays for shapes.
- Each control owns one back buffer, about 4 bytes per pixel. `Canvas::attach` frees it when the control hides or is destroyed. U1 should check the total buffer size of the new title bar and sidebar at 200 % scaling.
- `ui_canvas` guards the GDI+ path and the fallback. `renderer_spike.py` stays in the tree, so a later phase can repeat the comparison against `chrome=classic` and the shipped build.
