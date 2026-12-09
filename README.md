# smart86box_monitor

First bring-up firmware for **Waveshare ESP32-P4-WIFI6-Touch-LCD-4B** on **ESP-IDF v6.1.1**.
Everything is plain ESP-IDF (no Waveshare BSP layer): native `esp_lcd` MIPI-DSI, native PPA,
native `i2c_master`, native `i2s_std` and the official `esp_hosted` coprocessor stack.

## Feature set (batch 1)

| Module | File | What it does |
|---|---|---|
| Display | `main/display.c` | ST7703 720x720 over 2-lane MIPI-DSI, RGB565 DPI frame buffer, backlight, shared PPA SRM client, colour-bar self test |
| Touch | `main/touch.c` | GT911 over the shared I2C bus, address probe (0x5D / 0x14), polling read |
| Audio | `main/audio.c` | I2S duplex 16 kHz/16 bit driven by `esp_codec_dev` (ES8311 DAC + NS4150B amp, ES7210 ADC), tone + mic level |
| Network | `main/net.c` | ESP32-C6 hosted bring-up over SDIO, Wi-Fi scan (no connection yet) |
| Coprocessor OTA | `main/hosted_ota.c` | ESP-Hosted CP OTA from the `c6_fw` partition or from an HTTP URL |
| Board map | `main/app_board.h` | Every pin, taken from the board schematic |

## UI stack (batch 2): mooncake-ui port

`third_party/mooncake_ui` is a clone of <https://github.com/Forairaaaaa/mooncake-ui> (`main`,
`7bc2dbe`), wired in through `EXTRA_COMPONENT_DIRS` and configured by its own Kconfig
(`MCUI_ENABLE_CORE/KIT`, `MCUI_RENDER_VECTOR/EFFECTS/TTF`, `CODEC_QOI/PNG/JPEG/GIF`).

| Piece | File | What it does |
|---|---|---|
| Panel backend | `main/ui/board_display.cc` | 720x720 `IDisplayBackend`: two 720x24 RGB565 strips in internal SRAM, non-blocking PPA SRM per finished strip into the DPI frame buffer, cache sync, CPU-copy fallback, GT911 touch mapping |
| Rasterizer | `main/ui/dual_core_rasterizer.h` | port of the upstream Tab5 two-core rasterizer: CPU1 worker splits large fills/blits by rows (meshes by columns) with cache-line separated atomics |
| Host loop | `main/ui/example_host.cc` | `mcui::examples::IExampleApp` lifecycle (`Init/Update/Render/OnInput/OnFrameComplete`), `Compositor` in `RenderMode::kPartialStrip`, touch to `InputEvent`, telemetry, app switching |
| Memory policy | `main/ui/psram_allocator.h` | `IAllocator` that maps every non-DMA domain to PSRAM and only `kDmaSram` to internal SRAM |
| Ported apps | `main/ui/apps/<app>/` | verbatim upstream app sources; `entry.cc` only renames the singleton factory (`MCUI_EXAMPLE_ENTRY_FN`) so several apps coexist in one image |

Ported demos (all upstream code, no forks):

| App | Layer | Notes |
|---|---|---|
| `l1_benchmark` | L1 | 15 rasterization/dirty-region scenarios, 3x5 test grid, timing report |
| `l1_confetti` | L1 | tumbling paper physics, full-frame dirty coverage |
| `l1_thinking_orb` | L1 | dotted orb animation states |
| `l1_dynamic_island` | L1 + L2 | music capsule with spring transitions, touch |
| `l3_meters` | L3 | five auto-cycling gauges with `NumberFlow` readings |
| `l3_settings` | L2 + L3 | touch settings: inertial scroll, sliders, theme, reset dialog |
| `l1_m3_chat` | L1 + L2 | M3 Expressive chat; ported, off by default (see below) |
| `l1_cover_flow` | L1 + L2 | iPod-style cover flow + click wheel; ported, off by default |

Apps are initialised **once** and stay resident: re-running `Init()` on every visit cost 6-12 s on
the two heavy demos and showed up as a frozen screen, so only the first activation pays it.

Each app can also run on its own logical canvas (`AppEntry::canvas_w/h` in `main/ui/example_host.cc`):
the compositor rasterizes at that size and PPA upscales into the panel, which is how the two heavy
demos are given 480x480 / 320x240 instead of 720x720.

App switching: every 25 s (`CONFIG_APP_UI_AUTO_CYCLE_MS`), or tap the top-left 96x96 corner for
the next app, long-press it for the previous one. Telemetry is one line per 2 s:
`fps | render us | present us | dirty px | ppa/cpu submits | draw us | raster us | rasterizer
splits | strip height | heap`.
At 1.5 s into each app the scanout buffer is read back and logged as a 32x16 ASCII luminance
thumbnail plus a hash, which is the textual proof of what is actually on the glass.

Fonts/icons/artwork are baked at vendoring time (Pillow), not at firmware build time:

```bash
python3 third_party/mooncake_ui/examples/apps/l3_settings/prepare_assets.py \
        --downloads main/ui/apps/l3_settings/assets_dl \
        --output    main/ui/apps/l3_settings/generated \
        --bakers    third_party/mooncake_ui/tools/asset_baker
```

`l3_meters` and `l1_thinking_orb` take `--baker <path to bake_font.py>` instead, and
`l1_dynamic_island` takes `--bakers` without `--fallback`. Do not pass `--fallback` for a real
build: it emits stub headers with `kHasBakedFont == false`.

### Heavy demos: ported, measured, off by default

`l1_m3_chat` and `l1_cover_flow` build and run, but the software rasterizer cannot feed them at a
usable rate on this board, so they are compiled in and kept **out of the rotation**
(`CONFIG_APP_UI_HEAVY_APPS`, default `n`). Measured on device:

| app | canvas | init | first frame | steady | breakdown |
|---|---|---|---|---|---|
| `l1_m3_chat` | 720x720, sprite cache on | 11.5 s | 309 ms | 3-7 fps | draw 30-58 ms, raster 16-46 ms |
| `l1_m3_chat` | 480x480, sprite cache off | (once) | 0.3 s | **7 fps** | draw 15 ms, raster 100-106 ms |
| `l1_cover_flow` | 720x720 | 6.5 s | 1.8 s | 0.4-1 fps | draw 28-340 ms, raster 1.2-1.8 s |
| `l1_cover_flow` | 320x240 + 2x PPA upscale | 6.5 s | 0.2-1.2 fps | 0.2-1.2 fps | draw 26-65 ms, raster 200-440 ms |
| `l1_cover_flow` | 320x240 + shelf cache | 16.4 s | - | 0.2-1.2 fps | cache made init 2.5x worse, no per-frame gain |

Cover flow costs ~4.3 us/px (perspective mesh + bilinear sampling + reflection blur over the whole
canvas) against ~33 ns/px for the confetti quads, and it redraws its full canvas every frame, so
shrinking the canvas does not rescue it. Chat is dominated by per-frame text/bubble re-layout plus
the effects pass; disabling its precomposited glyph sprites trades a 11.5 s init for a 2-3x slower
raster, so the sprite cache stays on.

Turn them on with `idf.py menuconfig -> smart86box monitor -> Include l1_m3_chat and l1_cover_flow`.

### Memory split: internal SRAM vs PSRAM

Internal SRAM is the scarce resource (Wi-Fi + ESP-Hosted + audio + DMA already live there), so only
DMA-visible hot data stays in it:

| Buffer | Where | Size | Why |
|---|---|---|---|
| DPI scanout frame buffer | PSRAM (driver) | 1 MB | read by the DSI scanout engine, never touched by the CPU |
| Scanout strips (`PrimaryStripSurface`/`Secondary`) | internal SRAM, DMA | 2 x 34.5 KB (720x24) | written by the CPU, read by PPA: must be fast and DMA capable |
| `DualCoreRasterizer` object | internal SRAM | 640 B | per-draw state + the atomics both cores spin on |
| Frame arena (`Canvas`/text layout) | PSRAM | 96 KB | per-frame scratch, low frequency |
| Vector scratch | PSRAM | 64 KB | only used by vector primitives |
| Effects scratch (blur/shadow) | PSRAM | 192 KB | non-realtime post processing |
| Apps' own surfaces/frames | PSRAM (host allocator) | app dependent | never DMA targets |

Strips are allocated **before** Wi-Fi/hosted/audio come up (`ui_prepare_display()` from
`app_main`), because by the time the UI task starts the internal heap is fragmented into 7-31 KB
blocks and only 16-row strips fit. Early allocation yields 24-row strips, and moving every scratch
arena to PSRAM raises free internal SRAM from ~41 KB to ~63 KB steady state (122 KB at UI start).

Wi-Fi/lwIP were also tried in PSRAM (`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`,
`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096`); it made no measurable difference and was reverted, so
the networking stacks stay in internal RAM.

### Strip height: 24 rows, not 64

Measured on this board with `l1_confetti` (deterministic, full-frame dirty each tick):

| Strip height | Strip size | confetti render | fps |
|---|---|---|---|
| 16 rows | 23 KB | 18.9 ms | 41-43 |
| 24 rows | 34.5 KB | 17.7 ms | 44-46 |
| 32 rows | 46 KB | 78 ms | 12 |
| 32 rows (with different PSRAM/Wi-Fi placement) | 46 KB | 400 ms | 2.3 |

The 32-row cliff is reproducible on this panel and is *not* explained by the number of PPA
transactions (fewer, larger strips), so the backend keeps 24 rows and falls back to 16.

### Dual-core rasterization

`main/ui/dual_core_rasterizer.h` is the upstream Tab5 worker-rasterizer ported to this board: the
UI task runs on CPU0, a worker task on CPU1 draws the other half of every large command, and the
atomics both cores poll are cache-line separated. Numbers from the same build with
`CONFIG_APP_UI_DUAL_CORE` toggled:

| Scene | single core | dual core | gain |
|---|---|---|---|
| `l1_confetti` raster | 19.1-19.9 ms | 17.0-18.0 ms | ~10% |
| `l1_benchmark` window 1 | 25.5 ms | 19.2 ms | ~25% |
| `l1_dynamic_island` | 1.0-2.4 ms | 1.0 ms | parity |

The gain is bandwidth-bound rather than compute-bound: transformed blits already stream from
flash/PSRAM, so a second core mostly overlaps memory stalls. Keep it on — it never regressed.

### Scanout: single buffer, strip presents (known-good)

The DPI driver keeps one 720x720 RGB565 frame buffer in PSRAM (`num_fbs = 1`); every finished strip
is copied into it by PPA SRM and the DSI engine scans it out continuously. The compositor clears
each dirty tile before drawing it, so partially updated bands never show stale pixels.

An experimental `num_fbs = 2` + VSYNC swap variant was evaluated and reverted: with
`RenderMode::kPartialStrip` only the dirty tiles are rasterized, so writing them into an alternating
back buffer leaves everything else in that buffer one or more frames old — the screen showed
previous frames bleeding through and flickering. Correct double buffering would require
re-rasterizing or copying the full frame every time, which costs more than it saves on this board.

Tear-free would need a full-frame back buffer + a vblank swap of a complete frame; that is not what
the strip pipeline produces, so the single-buffer variant stays.

Diagnostics kept for this class of bug: 1.5 s into every app the firmware reads the frame buffer
back and logs a 32x16 luminance thumbnail, a 36-entry row-average colour profile and a hash.
Horizontal bands, stale scanlines and colour corruption show up in the row profile even when they
average out of the thumbnail.

### PPA raster acceleration: tried, measured, removed

An `IBlitFillAccelerator` over PPA fill / PPA 1:1 SRM was implemented and measured, then deleted
from the tree:

* **No speedup.** `l1_benchmark` window 1: 41.4 fps / 19.3 ms software vs 41.0 fps / 19.4 ms with
  ~610 PPA fills per second. A 720x24 block (17 k px) costs about as much in PPA setup + blocking
  completion as the software fill it replaces, and the compositor works in exactly those strips.
* **Blits never qualified.** Every `kBlit` source in these apps is a `constexpr` table in
  `.rodata`; PPA cannot read flash-mapped memory, and transformed/scaled/masked blits are out of
  scope for a bit-exact SRM copy.
* **It corrupted the panel.** PPA writes into the scanout/strip buffers are not coherent with the
  CPU's write-back cache for internal SRAM. Without maintenance the screen showed flickering blue
  horizontal bands (exactly the "background stripes" symptom); adding `esp_cache_msync()` before
  and after each block fixed the pixels but made rendering ~6x slower (3.6 fps on `l1_confetti`,
  249 ms/frame), and with the CPU1 raster worker writing the same strip the race is not fully
  closable anyway.

Conclusion: PPA stays where it pays off — the strip→scanout copy, which is fully amortised and
never touches cached memory the CPU writes.

### PPA usage (ESP-IDF release/v6.1)

`esp_driver_ppa` is a hard requirement of `main`, and every pixel that reaches the panel goes
through it:

1. **Boot colour bar** — `display_draw_colorbar()` submits one blocking
   `ppa_do_scale_rotate_mirror()` (RGB565 → RGB565, 720x720) into the DPI frame buffer.
2. **UI scanout** — `BoardDisplayBackend::SubmitPpaAsync()` submits one non-blocking SRM
   transaction per finished strip (`PPA_DATA_BURST_LENGTH_64`, `max_pending_trans_num = 2`,
   `ppa_client_register_event_callbacks()` completion semaphore) and waits only when the same
   strip slot is reused.

The API surface (`ppa_register_client`, `ppa_client_register_event_callbacks`,
`ppa_do_scale_rotate_mirror`, `ppa_srm_oper_config_t`) is the current `release/v6.1` one: the PPA
header in the toolchain (`v6.1.1`) is byte-identical to `origin/release/v6.1`.

## Board wiring used here

| Function | Pins |
|---|---|
| Shared I2C (GT911, ES8311, ES7210) | SDA 7, SCL 8, 400 kHz, port 1 |
| MIPI-DSI panel | RESET 27, BL_EN 33, BL_PWM 26 (active low) |
| Touch | RST 23, address 0x5D or 0x14 |
| I2S | MCLK 13, BCLK 12, WS 10, DOUT 9, DIN 11 |
| Speaker amp enable | 53 |
| ESP32-C6 SDIO | CLK 18, CMD 19, D0 14, D1 15, D2 16, D3 17, RESET 54 |

The SDIO wiring is exactly the `esp_hosted` default for P4 slot 1, so no pin override is needed.

## Components

Only what the board needs, at the smallest granularity available:

| Component | Why |
|---|---|
| `espressif/esp_hosted` 3.1.0 | SDIO link + Wi-Fi RPC + coprocessor OTA to the ESP32-C6 |
| `waveshare/esp_lcd_st7703` 2.0.0 | only upstream driver shipping the 720x720 DPI timing for this panel |
| `espressif/esp_lcd_touch` 1.2.1 + `esp_lcd_touch_gt911` 1.2.2 | GT911 controller |
| `espressif/esp_codec_dev` 1.6.2 | codec abstraction; already contains the ES8311 and ES7210 implementations, plus I2C ctrl / I2S data / GPIO interfaces |

`esp_codec_dev` replaced the hand-written ES8311/ES7210 register drivers: volume, mute, mic gain,
channel masks and sample-rate changes now come from the codec layer instead of a register table
in this repo.

## Multimedia roadmap (add only when the feature is needed)

| Component | Use case |
|---|---|
| `espressif/esp_audio_codec` | WAV/MP3/AAC/AMR/OPUS encode+decode, no pipeline |
| `espressif/esp_audio_effects` | AEC / NS / AGC / EQ on the 2-mic array |
| `espressif/esp-sr` | wake word and speech commands (AFE, needs PSRAM) |
| `espressif/esp_audio_simple_player` or `espressif/esp_player` | file/stream playback on top of esp_codec_dev |
| `espressif/esp_extractor` + `espressif/esp_muxer` | container demux/mux (MP4/TS/MP3) |
| `espressif/esp_capture` | camera/screen capture pipeline |
| `lvgl/lvgl` + `espressif/esp_lvgl_port` | UI on the 720x720 panel |
| `espressif/esp_new_jpeg` | JPEG decode for thumbnails/photos |

The full esp-adf stack (`audio_pipeline`, `audio_stream`, `av_stream`, `av_parser`) is deliberately
not used: it bundles several of the pieces above plus prebuilt libraries as one unit.

## ESP32-P4 rev 1.3 clock limits

Rev < 3.0 keeps CPLL at 360 MHz; only 40/90/180/360 MHz are reachable
(`rtc_clk_cpu_freq_mhz_to_config()` in `esp_hw_support/port/esp32p4/rtc_clk.c`).
400 MHz exists only on rev >= 3.0, where the app startup calibrates CPLL from 360 to 400 MHz.
Picking 400 MHz together with `ESP32P4_SELECTS_REV_LESS_V3` is accepted by Kconfig but asserts in
`esp_clk_init()` at boot, so `sdkconfig.defaults` pins 360 MHz and the top level `CMakeLists.txt`
fails the build if the combination is ever selected again.

```
CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y
CONFIG_ESP32P4_REV_MIN_100=y
CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_360=y
```

## Build

```bash
. /Volumes/ExtSSD/idf-6.1.1/export.sh
idf.py set-target esp32p4
idf.py build
idf.py -p PORT -b 2000000 flash     # 2 Mbaud measured ~1.26 Mbit/s on the CH343 bridge
idf.py -p PORT -b 115200 monitor    # console stays at the standard 115200
```

Wi-Fi credentials live in `idf.py menuconfig -> smart86box monitor`.

### Windows (PowerShell)

The three helper scripts ship in both flavours:

| POSIX | Windows |
|---|---|
| `tools/build_cp_firmware.sh` | `tools\build_cp_firmware.ps1` |
| `tools/flash_all.sh` | `tools\flash_all.ps1` |
| `tools/flash_cp_uart.sh` | `tools\flash_cp_uart.ps1` |

```powershell
# from an ESP-IDF PowerShell prompt, or pass the checkout explicitly
.\tools\flash_all.ps1 -Port COM5 -FlashBaud 2000000 -MonitorBaud 115200
.\tools\flash_all.ps1 -IdfPath C:\esp\v6.1.1\esp-idf -NoMonitor
.\tools\build_cp_firmware.ps1 -IdfPath C:\esp\v6.1.1\esp-idf
.\tools\flash_cp_uart.ps1 -Port COM7
```

* `-IdfPath` defaults to `$env:IDF_PATH`; the scripts dot-source `<IDF_PATH>\export.ps1` and stop with
  a clear error if it is missing.
* `-Port` is auto-detected (first `COMx`) when omitted, and the script prints what it found.
* `-FlashBaud` / `-MonitorBaud` default to 460800 / 115200; `-NoMonitor` skips the monitor step.
* Every native call is exit-code checked, so a failed `idf.py` stops the script instead of falling
  through to the next step.
* `C:\Path\To\script.ps1` may need `powershell -ExecutionPolicy Bypass -File ...` or
  `Unblock-File` on a fresh clone (files downloaded via git are not blocked, zip archives are).

These PowerShell ports were written and syntax-checked off-device (tree-sitter parse, no error
nodes); the POSIX scripts are the ones that have been exercised on this board.

## Coprocessor firmware / OTA

1. Build the C6 side image (ESP-Hosted coprocessor project, SDIO transport):

   ```bash
   tools/build_cp_firmware.sh          # produces ./c6_fw.bin
   .\tools\build_cp_firmware.ps1       # Windows equivalent
   ```

2. Put it into the host `c6_fw` partition (`0x20000`, 2 MB):

   ```bash
   esptool.py --chip esp32p4 -p PORT write_flash 0x20000 c6_fw.bin
   ```

3. Enable `smart86box monitor -> Update co-processor firmware on boot` and flash the host
   application. On the next boot the host pushes the image over SDIO
   (`esp_hosted_slave_ota_begin/write/end`), activates it and restarts, as required by the
   co-processor OTA handshake.

`hosted_ota_from_url()` does the same streaming from an HTTP(S) URL when the station is connected.

## Wi-Fi provisioning

Two standard, transport independent provisioning paths run in one place; both end with the
credentials persisted through `esp_wifi_set_config()` and a clean restart into station mode.

| Path | Component | Client |
|---|---|---|
| SoftAP setup page | `main/prov_web.c` on the protocomm httpd: `/` form, `/scan` AP list, `/connect` submit, catch-all redirect | any browser on `smart86box-XXXXXX` |
| Unified provisioning over SoftAP | `espressif/network_provisioning` 1.5.0 + `scheme_softap`, security 1 with POP | `esp_prov` python tool or any protocomm client |

Improv Wi-Fi over serial was dropped: the console UART can only be held by one process, so a
browser front end and `idf.py monitor` cannot coexist on this board.

Boot logic (`app_main`): without stored credentials the device starts the SoftAP transport
(`PROV_SMART86BOX`, POP `smart86`); with credentials it goes straight to STA and waits for an IP.
Provisioning persists the credentials and restarts.

The SoftAP page is the quickest path: join `smart86box-xxxxxx`, open `http://192.168.4.1/`, pick a
network from the card list (scanned once at provisioning start, `Scan again` refreshes), type the
password, connect. The layout is responsive: the user agent selects a `desktop` body class and the
card is centred at 520 px, phones get the full width variant. `main/prov_dns.c` answers every A query with
192.168.4.1 and every unknown GET is redirected to the page, so phones raise the "sign in to
network" sheet on their own.

```bash
# softap: join PROV_SMART86BOX, then (pyenv needs protobuf)
python managed_components/espressif__network_provisioning/tool/esp_prov/esp_prov.py \
       --transport softap --ssid smart86box-XXXXXX --passphrase smart86 \
            --pop smart86 --ssid "<target ap>" --password "<target psk>"
```

BLE provisioning is intentionally out of scope: the standard ESP-Hosted co-processor firmware ships
with `CONFIG_BT_ENABLED=n` and advertises no HCI capability, so no BLE controller exists behind the
SDIO link. Re-enabling it would mean rebuilding and re-flashing the C6 with a BT enabled build.

Provisioning state lives in NVS (`app/provisioned`); credentials left behind by older builds without
that marker are dropped at boot. `CONFIG_APP_PROV_FORCE_REPROVISION` erases stored credentials on
every boot for testing.

## Verified bring-up

Board: ESP32-P4 rev 1.3, 360 MHz, 32 MB flash, 32 MB PSRAM at 200 MHz.

```
st7703 720x720 up                     MIPI-DSI panel + PPA SRM client
gt911 ready at 0x5d                   touch over the shared I2C bus
es8311 + es7210 ready at 16000 Hz     I2S duplex via esp_codec_dev
net: co-processor link up             ESP32-C6 over SDIO slot 1, 4-bit, 40 MHz
net: scan: 24 access point(s)         Wi-Fi RPC through ESP-Hosted
ui.display: DPI 720x720 ready ...     two RGB565 strips in SRAM, PPA SRM scanout
ui.host: active app 1/6: l1_benchmark mooncake-ui Compositor in kPartialStrip
```

UI telemetry from the same boot (2 s window, 720x16 strips, software rasterizer on CPU1):

```
[l1_benchmark]     41.2 fps | render 19059 us | present 3384 us | ppa   3799 cpu 0 | splits  8829
[l1_confetti]      46.3 fps | render 17741 us | present 3169 us | ppa  24266 cpu 0 | splits 28440
[l1_thinking_orb] 155.6 fps | render  5620 us | present  503 us | ppa 221176 cpu 0 | splits  ...
```

`cpu 0` means every finished strip reached the panel through PPA; the CPU copy path is only a
fallback. Present cost is ~0.1-0.5 ms per second of frames, i.e. the scanout is fully hidden behind
rasterization.

The factory co-processor firmware reports `0.0.0` and does not implement the version RPC, so the
first boot runs the host driven OTA: 1.16 MB pushed in 1400 byte RPC chunks, then the C6 comes back
as `coprocessor=3.1.0 (match)` with SDIO software aggregation negotiated. The image hash is stored
in NVS, so later boots skip the transfer (`co-processor already runs this image`).

## Partition table

| Name | Type | Offset | Size |
|---|---|---|---|
| nvs | data | 0x9000 | 24 KB |
| otadata | data | 0xf000 | 8 KB |
| phy_init | data | 0x11000 | 4 KB |
| c6_fw | data (0x40) | 0x20000 | 2 MB |
| factory | app | 0x220000 | 8 MB |
