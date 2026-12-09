## Target

- Board: Waveshare **ESP32-P4-WIFI6-Touch-LCD-4B** (ESP32-P4 rev 1.3 @ 360 MHz, 32 MB PSRAM @ 200 MHz, 32 MB flash)
- Panel: ST7703 4" **720x720** MIPI-DSI, 2 lanes, RGB565 DPI, GT911 touch
- Toolchain: ESP-IDF **v6.1.1**; mooncake-ui `main` @ `7bc2dbe` (v0.2.0-1)
- Port: <https://github.com/parker-int64/smart86box-monotor> — apps are upstream `examples/apps/*` used unmodified through `IExampleApp` (one `entry.cc` per app only renames `MCUI_EXAMPLE_ENTRY_FN` so six apps coexist in one image)
- Host backend: `main/ui/board_display.cc` (`RenderMode::kPartialStrip`, two 720xN RGB565 strips in internal SRAM, non-blocking PPA SRM per finished strip, CPU fallback), `main/ui/dual_core_rasterizer.h` (port of `platforms/m5stack_tab5_esp32p4/main/tab5_dual_core.h`), `main/ui/example_host.cc` (app loop + telemetry)

Measurements are the 2 s telemetry windows printed by the firmware (`fps | render us | present us | dirty px | PPA submits | raster splits | strip height`).

## 1. Strip height: 32 rows is 4-20x slower than 16/24 rows

`l1_confetti` (deterministic, full-frame dirty), same build, only the strip height changed:

| strip rows | strip size | raster | fps |
|---|---|---|---|
| 16 | 23 KB | 18.9 ms | 41-43 |
| **24** | 34.5 KB | **17.7 ms** | **44-47** |
| 32 | 46 KB | 78-85 ms | 12 |
| 32 + `IBlitFillAccelerator` (PPA fill) | 46 KB | 89-460 ms | 2-9 |

32 rows issues **fewer** PPA SRM transactions per frame (23 vs 45) and the same total bytes, yet it is ~4.5x slower; `present` also jumps from ~3 ms to ~30 ms per frame. The effect is stable across PSRAM/Wi-Fi placement variants and with PPA raster acceleration off, so it is not transaction bookkeeping. We could not explain it from the driver side and currently ship 24 rows (`main/ui/board_display.cc`, `kCandidateHeights`).

Is there a known constraint on PPA source block height / SRM buffer size that would produce this cliff? Anything in the strip sizing guidance we should be honoring?

## 2. Two-core rasterizer: ~10-25%, but the worker must not share the caller's core

Same build, `CONFIG_APP_UI_DUAL_CORE` toggled:

| scene | single core | dual core | gain |
|---|---|---|---|
| `l1_confetti` raster | 19.1-19.9 ms | 17.0-18.0 ms | ~10% |
| `l1_benchmark` (first scenario) | 25.5 ms | 19.2 ms | ~25% |
| `l1_dynamic_island` | 1.0-2.4 ms | ~1.0 ms | parity |

The gain is bandwidth bound: transformed blits stream from flash/PSRAM, so CPU1 mostly absorbs memory stalls.

Porting gotcha worth a comment in `tab5_dual_core.h`: the first version pinned the UI task to core 1 *and* the worker to core 1 (same core, equal priority, `WaitWorker()` busy-waits). `l1_confetti` then ran at 78 ms/frame (12 fps) instead of 19 ms; moving the host task to core 0 restored 19 ms and added the gain. The header currently says only "worker pinned to CPU1"; an explicit "must differ from the caller's core" note (or an assert on `xPortGetCoreID()`) would have saved that debugging round.

## 3. PPA raster acceleration (`IBlitFillAccelerator`) does not pay off here

Implementation: PPA fill for opaque solid rects, PPA SRM for unscaled/unrotated opaque RGB565 blits, 8192 px minimum block.

- **Fills: no gain.** `l1_benchmark` window 1: 41.4 fps / 19.3 ms software vs 41.0 fps / 19.4 ms with ~610 PPA fills/s. The compositor hands out 720x24 blocks (17 k px); PPA register setup plus blocking completion costs about the same as the software fill it replaces.
- **Blits: never qualify.** Every `kBlit` source in these apps is a `constexpr` table in `.rodata`; PPA cannot read flash-mapped memory. Transformed/scaled/masked blits are outside a bit-exact SRM copy anyway.
- **Correctness trap.** PPA writing into the CPU-cached internal-SRAM strips produced flickering horizontal bands (row-average profile alternated between `0x10a4` and `0x0094`). Adding `esp_cache_msync()` before/after each block fixed the pixels but cost ~6x (3.6 fps, 249 ms/frame on `l1_confetti`); with CPU1 writing the same strip concurrently the window is not cleanly closable.

We removed the accelerator and keep PPA only for the strip→scanout copy, where it is fully amortised. Suggest a note in `references/hardware-and-acceleration.md` §3: on ESP32-P4, PPA targets are CPU-cached SRAM, so `FinishSurface`/per-op coherency has to be spelled out, and the practical minimum block size on a strip pipeline is large.

## 4. `kPartialStrip` + naive double buffering = previous-frame bleed

We tried the driver-supported swap (`num_fbs = 2`, `esp_lcd_panel_draw_bitmap()` on a buffer inside `fbs[]` only reprograms the scanout address + flushes cache, no copy). With `kPartialStrip` the compositor rasterizes **only dirty tiles**, so alternating buffers leaves every untouched region one or more frames old — visible as previous-frame bleed/flicker, not tearing. Reverted to a single scanout buffer; that is the configuration that ships.

Worth one line in the docs next to "Verify the real display pipeline": tear-free double buffering needs a full-frame back buffer, which the strip pipeline does not produce.

## 5. Memory placement that made it work

- Strips in **internal SRAM, allocated before Wi-Fi/hosted/audio init**. Allocated later, the internal heap is fragmented into 7-31 KB blocks and only 16-row strips fit; early allocation gives 24 rows.
- Frame arena (96 KB), vector scratch (64 KB), effects scratch (192 KB) in **PSRAM** via a host `IAllocator` (`main/ui/psram_allocator.h`); free internal SRAM went 41 KB → 63 KB steady state.
- Moving Wi-Fi/lwIP to PSRAM (`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`) gave no measurable gain and was reverted.

## Shipped numbers (24 rows, dual core, single buffer, PPA scanout only)

```
l1_benchmark        41.4 fps | render 19059 us | present 3384 us | splits  9015
l1_confetti         46.3 fps | render 17741 us | present 3169 us | splits 28440
l1_thinking_orb    155.6 fps | render  5620 us | present  503 us
l1_dynamic_island  217.9 fps | render  1106 us | present  160 us
l3_meters           93.0 fps | render  2956 us | present  373 us
```

The library itself needed no changes; the port is ~700 lines of host code. Happy to PR any of the doc notes above if you want them upstream.
