# xocd2 — Handoff: replicate the source profile profile on capella (nvdriver / GSP-RM 620)

Written 2026-12-13 ~21:50 by the OpenCode session, after the user asked for a
handoff. **Read the "CURRENT BOX STATE" section first.**

Original plan/profile: `/home/goose/ocx.md`.
This file: findings since that doc + next steps.

---

## 0. CURRENT BOX STATE — IMPORTANT

The GPU is currently **GSP-wedged** and the nvdriver stack is **partially
unloaded**. Do not start by writing to the GPU.

What happened:
- While testing the 901b/d01c control under a GPC clock lock, I wrote
  `mode=1` at record+0x08 with `freq=+60000` at record+0x0c on the XBAR
  record (record 1).
- SET returned 0 and readback echoed the values, but clocks immediately
  collapsed (GPC 57 MHz, XBAR 710 MHz) and the GPC lock was lost.
- The next SET returned `0x65` (TIMEOUT), later ones `0x55` (NOT_READY).
  `CLK_MEASURE_FREQ` started failing (`0x1f`/`0x56`/no data).
- dmesg logged a GSP-RM error:
  `GSP-RM error log: Xid, runlist, chid 62 4294967295 4294967295: 32498436 ...`
  (Xid 62 range; GSP-RM handler stopped responding).
- `nvidia-smi` now reports clocks as `[Unknown Error]`, P5, ~30.8 W, 34 C.
  Power/temp still readable; clocks are not.
- `nvidia-smi -rgc` / `-lgc` fail with Invalid Argument.

Module state right now:
- `nvidia-persistenced` stopped.
- `nvidia_rs_drm`, `nvidia_rs_modeset_bridge`, `nvidia_rs_uvm_bridge`,
  `nvidia_rs_modeset` were unloaded successfully.
- `nvidia_rs` is still loaded with **refcount 1**; `rmmod nvidia_rs` fails.
  The remaining ref is almost certainly internal/wedged-GSP state.
- Result: only `nvidia_rs.ko` is loaded; the bridge/drm modules are gone.
  `/dev/nvidia*` may still exist, but clock telemetry is broken.

**Recovery: reboot is the reliable path.** The box has no display manager,
no Docker containers, and only the user's SSH session. After reboot the
modprobe config reapplies `gpc_clk_offset_mhz=264 mem_clk_offset_mhz=6000`
and nvidia-persistenced returns, so the pre-test baseline is restored.

If a reboot is not acceptable, try in this order:
1. Find the last `nvidia_rs` refholder:
   `sudo lsof /dev/nvidia* /dev/nvidia-rs*` and `lsmod | grep nvidia`.
   Stop anything using it (`nvidia-persistenced` already stopped).
2. `sudo modprobe -r nvidia_rs` once refcount is 0.
3. Reload the stack:
   `sudo modprobe nvidia_rs; sudo modprobe nvidia_rs_modeset;
    sudo modprobe nvidia_rs_drm; sudo modprobe nvidia_rs_uvm_bridge;
    sudo modprobe nvidia_rs_modeset_bridge`
4. `sudo systemctl start nvidia-persistenced`
5. Verify `nvidia-smi --query-gpu=clocks.gr,clocks.mem,pstate --format=csv`
   returns real numbers (expect ~457 MHz / 405 MHz / P8 when idle).
If the module reload cannot bring clocks back, a PCI function reset or
reboot is required.

Until clocks are readable again, **do not run any 901b/d01c SET tests**.

---

## 1. Goal and profile

Replicate the confirmed Windows the source v0.50.9 profile profile (RTX 5090, VBIOS
98.02.2E.40.7F) on capella:

| Domain | Clock offset | Voltage offset |
|---|---:|---:|
| GPC / core | +247 MHz | -35 mV (NVVDD) |
| XBAR | +489 MHz | -12 mV (MSVDD) |
| SYS | +472 MHz | -10 mV (MSVDD) |
| Video / NVD | +420 MHz | -8 mV (MSVDD) |
| Memory | +3999 MHz | shelved by user |

Also active in the Windows profile: NVVDD 800–1065 mV, MSVDD 870–1065 mV,
MSVDD overvoltage +2 mV. Those are VBIOS-level limits; no runtime RM control
has been found under nvdriver (see ocx.md §5).

Boot params already on capella: `gpc_clk_offset_mhz=264`,
`mem_clk_offset_mhz=6000` (= +3000 MHz effective). **264 vs 247 is an open
user decision** (ocx.md §1); do not change the boot param without asking.

---

## 2. Environment / access

- Host capella, kernel `7.3.8-1-cachyos`.
- Driver: clean-room Rust `nvidia_rs.ko` v0.2.0, GSP-RM **620.85.02**
  (the user explicitly corrected: this is **not** NVIDIA's 620 driver).
  Stock nvidia modules blacklisted in `/etc/modprobe.d/nvdriver.conf`.
- `/dev/nvidia0` and `/dev/nvidiactl` are world-rw. GET works unprivileged;
  SET requires root (otherwise status `0x1b`).
- sudo password: `123qwe`.
  NOPASSWD only for `nvidia-smi -lgc *`, `-rgc`, Xorg toggles.
- CUDA 13.5 userspace and `/opt/cuda/bin/nvcc` are installed, but
  **CUDA currently fails**: `cuInit=100`; dmesg shows UVM `0x4b`
  `rmStatus=0x10006`, RM `0x2080012f` `0x56`, `0x20802a0c` `0x1b`.
  No CUDA load generator until that is fixed (or use Vulkan/inference).
- Useful no-CUDA load proxy: `sudo -n nvidia-smi -lgc 2500` forces P5 and
  boosts XBAR/SYS to ~2.25 GHz at only ~28–31 W. `-rgc` unlocks (it errors
  if no lock is active; harmless).
- GPU is shared with the Basalt inference server. No containers were
  running during these tests; keep writes transient and restore.

---

## 3. Confirmed protocol facts (620 ABI)

ioctl scaffolding is the same as `xbar-probe/write_test.c`:
`/dev/nvidiactl` + `/dev/nvidia0`, `NV_ESC_REGISTER_FD`, `NV_ESC_RM_ALLOC`
(NV01_ROOT → NV01_DEVICE_0 → NV20_SUBDEVICE_0), then `NV_ESC_RM_CONTROL`
with `NVOS54_PARAMETERS`.

Statuses seen/known:
`0x0` OK · `0x1b` INSUFFICIENT_PERMISSIONS · `0x1f` INVALID_ARGUMENT ·
`0x25` INVALID_DATA · `0x40` INVALID_STATE · `0x55` NOT_READY ·
`0x56` NOT_SUPPORTED · `0x65` TIMEOUT.

### 3.1 CLK_DOMAINS_GET_INFO — 0x20809019, 10800 bytes

`10800 = 48-byte header + 32 entries × 336 bytes`.

Header words observed (idle, 2026-12-13):
```
+0x00 = 0xff        +0x04 = 0x1ff (9 domains present)
+0x08 = 0x850       +0x0c = 0x0038005f
+0x10 = 0x03fc005f  +0x14 = 0x0038005f
+0x18 = 0xbf        +0x1c = 0x5
+0x24 = 1000        +0x28 = 0xffff0000
```
Entry base = `48 + i*336`.
- `entry+0x00` is a type/marker: `0x00011010` or `0x00001010`.
- `entry+0x04` is the **domain id**: `1` GPC, `2` XBAR, `0x10` MCLK,
  `4` SYS, `0x100000` NVD, `0x80000`, `0x200000`, `0x40` DISP.
- Presence is bit `i` of header+0x04 (0x1ff).
- Observed fixed slot order:
  `0 GPC(1) · 1 XBAR(2) · 2 MCLK(0x10) · 3 SYS(4) · 4 NVD(0x100000)
   · 5 0x80000 · 6 0x200000 · 7 DISP(0x40) · 8 empty`
  This order is important: the 901b records are indexed by the same slots.

Entry payload words worth noting (idle dump):
- XBAR entry `+0x24 = 0xfc18ff11` (i16 pair −239, −1000),
  `+0x28 = 1000`.
- SYS `+0x24 = 0xfc18ff0f`, NVD `0xfc18ff0e`, GPC `0xfc18ff0d`,
  MCLK `0xfc18ff0c`, DISP `0xff07`.
- GPC `+0x30/+0x38 = 15000`; XBAR/SYS/NVD `+0x30/+0x38 = 15000`;
  MCLK `+0x28 = 3000`.
These are likely min/max/range fields, but the exact layout is not decoded.

### 3.2 CLK_DOMAINS_GET_CONTROL — 0x2080901b, 1980 bytes

`1980 = 60-byte header + 32 records × 60 bytes`.

Header:
- `+0x00 = 0xff` (constant in all probes so far).
- `+0x04` echoes the input mask (GET selects records with this).
- `+0x08 = 0x01010000` constant.
- rest zero.

GET behavior:
- mask 0xff → 8 non-zero records.
- mask 0x1f → 5 records.
- mask 0xffffffff → status `0x25`.
- Packing is **fixed slots**: GET mask 0x2 returns only rec1 (at +120),
  mask 0x8 only rec3, mask 0x10 only rec4. Records outside the mask are
  zeroed in the returned block.

Baseline record (every slot): 15 u32 words, only word0 non-zero:
`+0x00 = 0x1010 (4112)`, `+0x04 .. +0x38 = 0`.

### 3.3 CLK_DOMAINS_SET_CONTROL — 0x2080d01c, 1980 bytes

SET replaces the whole group. Always read the full 1980-byte block first,
modify, SET, read back, and restore + verify by memcmp.

Observed SET behavior (important, still not fully understood):
- SET with `+4=0xff` and a modified `+0x04` word in all records returned 0
  and GET echoed the values exactly.
- SET with `+4=0x2` (single-record mask) and rec1 `+0x04=60000` returned 0,
  but GET showed `+0x04=0`; no clock change. So a full-mask echo is **not**
  proof of a hardware effect, and single-bit masks may not program.
- With `+4=0xff`, rec1 `+0x08=0`, `+0x0c=60000` returned 0, echoed, restore
  clean, but XBAR measure only moved noise-level (+6 MHz).
- With `+4=0xff`, rec1 `+0x08=1`, `+0x0c=60000` returned 0, echoed, then the
  GSP wedged (see §0). **Never test `mode=1` blindly again.**
- Attempts to write only `+0x08` or only `+0x0c` returned `0x55` after the
  wedge; earlier at idle, writes to `+0x08..+0x18` across all records
  returned `0x40`.

Do not trust SET status/readback alone. Measure a domain clock or at least
watch power/state.

### 3.4 CLK_MEASURE_FREQ — 0x20809006, 8 bytes

`{u32 domain_mask, u32 khz_out}`.

Confirmed mapping:
| mask | domain | idle (P8) | under `-lgc 2500` (P5) |
|---:|---|---:|---:|
| 0x1 | GPC | 57.2 MHz | 312.7–313.2 MHz (!) |
| 0x2 | XBAR | 885.1 MHz | 2244–2253 MHz |
| 0x4 | SYS | 703.0 MHz | 2261–2276 MHz |
| 0x8 | HUB | 540.1 MHz | 540.8 MHz |
| 0x10 | MCLK | 403.9 MHz | 807.5 MHz |
| 0x40 | DISP | 675.0 MHz | 674.0 MHz |
| 0x100000 | NVD | 160–168 MHz | 690–845 MHz |
| 0x20/0x80/0x100 | — | 0x1f | 0x1f |

The GPC measure is not the locked frequency; use XBAR/SYS/NVD deltas for
differential probes, and `nvidia-smi clocks.gr` for the core.

### 3.5 9029/9030/d031 family (GPC + MCLK only)

Different, smaller family used by nvdriver's boot offsets:
- `0x20809029` GET_INFO 904 B
- `0x20809030` GET_CONTROL 1544 B
- `0x2080d031` SET_CONTROL 1544 B
- 8-byte header + 32 × 48-byte records; offset field at record+0x10.
- GPC units ×1000 kHz per MHz; MCLK ×500 kHz per effective MHz.
- 9029 bounds: GPC ±1,000,000 kHz (±1000 MHz);
  MCLK −1,000,000 / +3,000,000 kHz (−1000/+3000 MHz).
- Current `mem_clk_offset_mhz=6000` sits exactly at the MCLK ceiling.
- `gsp_clk_offset.rs` in the nvdriver source decodes this family; it does
  **not** parse 901b/d01c.

---

## 4. What is known about the 901b/d01c record layout

### 4.1 R610 reference (works, from Loong0x00 / LACT #1147)

R610 block `0x83c = 2108 = 60-byte header + 32 × 64-byte records`.
XBAR is record index 1, base `+0x7c`.
- record `+0x08`: frequency-offset mode (demo writes **0**)
- record `+0x0c`: signed frequency offset in kHz
- record `+0x10`: rail 0 offset (NVVDD) in µV
- record `+0x14`: rail 1 offset (MSVDD) in µV
- demo applied +60 MHz XBAR and +20 mV MSVDD with mode 0, readback exact,
  and measured XBAR change; restore clean.

### 4.2 620 difference

620 block is `60 + 32 × 60` = 4 bytes/record smaller than R610. Candidate
layouts, in order of preference:
- **H1 (trailing u32 removed):** fields unchanged from R610:
  `+0x08` mode, `+0x0c` freq kHz, `+0x10..+0x1c` rail deltas.
  Test A echoed `+0x0c` but produced no clock effect with mode 0.
- **H2 (leading u32 removed):** `+0x04` mode, `+0x08` freq,
  `+0x0c..+0x18` rails.
- **H3:** `+0x00` marker stays, `+0x04` mode, `+0x08` freq, rails after.

The `+0x04` write test (all records, mask 0xff) echoed but had no effect
when targeted; treat `+0x04` as unknown (possibly a mask/flags field).

### 4.3 NVAPI structs (LACT PR #1266) — semantics only

NVAPI's `ClockClkDomainsControlV2` is **not** the RM ABI (its per-domain
struct is hundreds of bytes), but its type constants and delta layout are
strong clues:
- `CLOCK_CLK_DOMAIN_TYPE_40_PROG = 0xA`
- `CLOCK_CLK_DOMAIN_TYPE_50_PROG_PHYSICAL = 0xF`
- per-type delta: `{ i32 freq_delta_khz; i32 volt_delta_uv[4]; }`
- rail 1 = MSVDD; rail 0 = NVVDD (core)
- v40 variant has an 8-byte prefix before the delta; v50 has 16 bytes.
- Info entry has i16 `freq_delta_min_mhz` / `freq_delta_max_mhz` at the end
  of the per-type data.
- nvoc issue #14 adds: entry layout depends on a **board-object type byte**,
  `0x10` on Blackwell, `0x0b` on older gens (shifted by 4 bytes); rail 1 is
  MSVDD. XBAR/SYS allowed range on GB202 is ±1000 MHz.

### 4.4 nvdriver binary details (if you go RE again)

- `/lib/modules/7.3.8-1-cachyos/updates/nvdriver/nvidia_rs.ko` has full
  DWARF (not stripped).
- 620 control table in `.rodata` at file offset `0x348010`, 485 entries ×
  24 bytes: `{u32 magic 0x004b01b3, u32 ctrl_id, u8 0x48/0x44, u8 flags,
  u16 param_size, u32 name_ref}`.
  - `901b` → `_nv057529rm`, 1980 bytes
  - `d01c` → `_nv057532rm`, 1980 bytes
- The driver forwards these raw to GSP-RM; it does not interpret the
  records. The layout lives in the GSP-RM 620 ABI.
- GSP firmware: `/lib/firmware/nvidia/620.85.02/gsp_ga10x.bin` (18 MB
  ELF REL; `.fwimage` at 0x40/0x1165000) and `gsp_tu10x.bin`.
  `strings` does **not** contain `_nv057529rm`/`_nv057532rm`; symbol-based
  RE from firmware is not straightforward.
- `gsp_route_trace` module param exists (`N` currently); could log GSP
  routing if enabled.
- Source checkout: `/tmp/opencode/nvdriver-6a82d2f0` (commit 6a82d2f0,
  the installed build). `src/nvidia/src/rmapi/nvml_ctrl.rs` documents the
  10800-byte GET_INFO layout; `gsp_clk_offset.rs` covers 9029/9030/d031;
  `ctrl_ext2.rs` only has GV100 stubs for 901b/d01c.

---

## 5. Probe tools on the box

`/home/goose/xbar-probe/`:
| File | Purpose |
|---|---|
| `write_test.c` / `write_test` | older 901b write test (idle; all-record mask) |
| `probe_fam1.c` | 9019/901b read probe |
| `probe_ids.c` | control-ID status matrix |
| `bounds.c` | 9029/9030 dumps + measure sweep |
| `xbar_clock_demo.c` | Loong0x00 R610 demo (read + write paths) |
| `inspect.c` / `inspect` | **read-only decoder**: full 9019 header/entries, 901b masks 0xff/0x1f/0xffffffff, measure sweep; writes `/tmp/opencode/ctrl-baseline.bin` |
| `probe2.c` / `probe2` | new differential probe; modes: 0 GET slot packing, 1 R610 layout hypotheses, 2 mask placement, 3 `+0x04` mask checks, 4 single-field sweep |
| `load.cu` / `load` | CUDA spin kernel (currently fails: no CUDA device) |
| `cuinit.c` / `cuinit` | tiny CUDA enum test (`cuInit=100`) |

Other artifacts:
- `/tmp/opencode/ctrl-baseline.bin` — 1980-byte baseline from GET mask 0xff.
- `/tmp/opencode/inspect.out` — full idle dump.
- `/tmp/opencode/nvdriver-6a82d2f0/` — driver source.
- `/tmp/opencode/LACT-master/` — LACT source (no raw 901b code in master).
- `/tmp/opencode/lact-1266.diff` — NVAPI V4/V2 struct definitions.
- `/tmp/opencode/issue1147.json`, `issue1177.json` — R610 layout/context.

Build:
```
cd ~/xbar-probe
cc -std=gnu11 -O2 -Wall -Wextra inspect.c -o inspect
cc -std=gnu11 -O2 -Wall -Wextra probe2.c -o probe2
```

---

## 6. Next steps (do in this order)

1. **Recover the GPU** (reboot recommended). Verify:
   `nvidia-smi --query-gpu=clocks.gr,clocks.mem,power.draw,pstate --format=csv`
   returns real clocks, ~457/405 MHz, P8, ~17 W when idle.
2. **Re-establish baseline**:
   `./inspect` (read-only) must show status 0 for 9019/901b, 8 records with
   `+0=0x1010`, and real measure numbers. Save a fresh
   `/tmp/opencode/ctrl-baseline.bin`.
3. **Do not repeat `mode=1` at +0x08.** Treat any unknown non-zero mode
   word as dangerous. If a mode is needed, test 0 first and only one field
   at a time.
4. **Prove SET mask semantics safely.** Keep `+4=0xff` for SET; modify only
   the target record. GET with 0xff, compare readback, and measure before
   calling it applied. Do not use single-bit SET masks until proven.
5. **Find the frequency-offset field with a clock effect.** Under
   `sudo -n nvidia-smi -lgc 2500` (P5, XBAR/SYS ~2.25 GHz):
   - Try H1: rec1 `+0x08=0`, `+0x0c=+50000` → SET, GET, measure XBAR.
   - Try H2: rec1 `+0x08=+50000` (leave `+0x04=0`), measure.
   - A successful candidate gives SET 0, readback exact, and an XBAR
     change of roughly the requested amount (units: 50000 kHz = 50 MHz;
     verify whether MCLK-style ×500 applies — it should not for XBAR).
   - Restore baseline and memcmp after every attempt.
6. **Map records to domains by effect.** rec1 = XBAR, rec3 = SYS,
   rec4 = NVD are fixed slot identities from GET_INFO; confirm with a small
   positive offset on each and the matching measure mask.
7. **Find voltage (rail) fields.** Likely adjacent i32s after the freq
   field (H1 `+0x10..+0x1c`, H2 `+0x0c..+0x18`); rail 0 = NVVDD,
   rail 1 = MSVDD. Use readback as the writable oracle and small values
   (−12000 µV = −12 mV). Voltage offsets generally won't change measured
   clocks at fixed load; readback + stability is the test. Watch for
   `0x40`/`0x1f` and stop on `0x65`/`0x55`.
8. **Core −35 mV / NVVDD:** if 901b/d01c has no GPC rail0 field, fall back
   to the 9030/d031 family, other RM voltage controls, or the VBIOS/Vix
   route (ocx.md §5). Do not assume 901b covers NVVDD.
9. **Build `ocx-setter`** only after fields are confirmed: full 1980-byte
   read-modify-write, readback verify, restore-on-mismatch, apply clock
   offsets first (XBAR +489, SYS +472, NVD +420 MHz), verify under load,
   then MSVDD −12/−10/−8 mV. GPC +247 via 9030/d031 or the boot param.
10. **Persistence:** `/etc/systemd/system/ocx.service` (oneshot, after
    nvidia_rs is up) running ocx-setter. Do not enable it without user
    confirmation.
11. **Ask the user:** (a) 264 vs 247 core offset; (b) whether to apply the
    final profile. Do not leave the box in the applied state without that.

---

## 7. Gotchas learned

- `SET` status 0 + readback exact does **not** mean the hardware applied it.
  Measure a domain clock (or at least power/state) before trusting it.
- SET replaces the whole 1980-byte group; always RMW and restore.
- GET packs fixed slots; mask bits select slots, not compact indices.
- `0x40` often means an invalid combination/state, not a size error.
- `0x65` TIMEOUT followed by `0x55` NOT_READY means the GSP handler is
  wedged — stop writing, recover, do not "try once more".
- A single bad mode write can drop the GPC clock lock and wedge GSP-RM.
- MSVDD is shared by XBAR/SYS/NVD; positive voltage costs power, negative
  may destabilize. Readback success ≠ stability.
- 600 W cap: apply clocks first, verify, then voltage (ocx.md §7).
- The GPC `CLK_MEASURE_FREQ` value is not the locked core clock; use
  `nvidia-smi clocks.gr` for GPC.
- `nvidia-smi -lgc 2500` is a good no-CUDA P5 proxy but it interacts with
  the GPC offset; unlock with `-rgc` after tests (it errors if no lock).
- CUDA is currently unusable (`cuInit=100`, UVM `0x4b`/`0x10006`); fix that
  or use Vulkan/inference for real load if needed.
