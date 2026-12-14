# OCX — replicate the the source profile profile on capella (Linux / nvdriver)

Written 2026-12-13 by the Hermes agent session. Goal: get the confirmed the source profile
overclock/voltage profile from the Windows RTX 5090 rig running on capella
(192.168.1.108, CachyOS, kernel 7.3.8-1-cachyos), which runs the clean-room
**nvdriver** stack (`nvidia_rs.ko` v0.2.0, GSP-RM 620.x/580), not the stock
NVIDIA open kernel modules. Stock `nvidia*` modules are blacklisted in
`/etc/modprobe.d/nvdriver.conf`.

Source profile: the source v0.50.9 profile on Windows, RTX 5090, driver 617.42,
VBIOS 98.02.2e.40.7f, profile name "asdf".

---

## 1. The settings (confirmed 2026-12-13)

### NVVDD / CORE
| Control | Value | State |
|---|---|---|
| Voltage min / max | 800 – 1065 mV | active |
| Core clock offset | +247 MHz | active |
| Core voltage offset | −35 mV | active |
| Clock min / max | (0 – 3090 shown) | off |
| Overvoltage limit (NVVDD) | 0 mV | off |

### MSVDD / FABRIC
| Control | Value | State |
|---|---|---|
| Voltage min / max | 870 – 1065 mV | active |
| XBAR clock offset | +489 MHz | active |
| SYS clock offset | +472 MHz | active |
| Video clock offset | +420 MHz | active |
| Overvoltage limit (MSVDD) | +2 mV | active |
| XBAR voltage offset | −12 mV | active |
| SYS voltage offset | −10 mV | active |
| Video voltage offset | −8 mV | active |

### MEMORY / VRAM
| Control | Value | State |
|---|---|---|
| Memory clock offset | +3,999 MHz | **SHELVED** (see §5) |

### Dropped / off
- Boost lock: ignored per user.
- POWER / BOOST / COOLING: everything off (power limit 100 %, board input
  current 70 A, fan control 30 %, power cap 600 W, voltage boost 0 %).
  No power-limit changes to replicate.

### Discrepancy flag (do not touch without user word)
`/etc/modprobe.d/nvdriver.conf` currently boots the GPU with
`gpc_clk_offset_mhz=264` — the profile says **+247**. The Windows profile and
the capella boot param disagree. User decides which is canonical.

---

## 2. What is already live on capella (pre-existing, not from this work)

- Boot offsets via nvdriver module params: `gpc_clk_offset_mhz=264`,
  `mem_clk_offset_mhz=6000` (= +3000 MHz effective, 2:1 convention).
- `nvidia-smi`: RTX 5090, 3127 MHz core / 16801 MHz mem, ~275 W draw,
  600 W power limit. Container `basalt-qwen4` (the inference server) runs on
  this GPU — keep test writes small and transient.
- Device nodes `/dev/nvidiactl`, `/dev/nvidia0` are world rw: **GET** controls
  work unprivileged; **SET** controls require root (non-root SET returns
  status 0x1b = INSUFFICIENT_PERMISSIONS).

---

## 3. What the probes proved (all read-only except the controlled write test)

### 3.1 The the source profile mechanism is ALIVE under nvidia_rs — it just needs 620-gen struct sizes
The RM "CLK_DOMAINS" control family (the same mechanism the source profile / LACT PR
#1158 / Loong0x00's demo use) is accepted by nvidia_rs, but only at the
620-generation parameter sizes from its control table. The R610 (610.x
driver) sizes from Loong0x00's demo are REJECTED with 0x1f.

| Control | ID | R610 size (610.x) | 620 size (nvidia_rs table) | Probe result @620 size |
|---|---|---|---|---|
| CLK_DOMAINS_GET_INFO | 0x20809019 | 12336 (0x3030) | **10800** | status 0x0, real domain data |
| CLK_DOMAINS_GET_CONTROL | 0x2080901b | 2108 (0x83c) | **1980** | status 0x0, structured block |
| CLK_DOMAINS_SET_CONTROL | 0x2080d01c | 2108 (0x83c) | **1980** | status 0x0 under root (see 3.3) |
| CLK_MEASURE_FREQ | 0x20809006 | 8 | 8 | status 0x0, per-domain physical clocks |

Status code decoder (from nvidia_rs source, `gsp_route.rs` / abi):
0x0 OK · 0x1b INSUFFICIENT_PERMISSIONS · 0x40 INVALID_STATE ·
0x1f INVALID_ARGUMENT (e.g. wrong struct size) · 0x56 NOT_SUPPORTED (unknown
control — verified with a 0xdeadbeef baseline).

### 3.2 Control block layout (620 generation, 1980 bytes) — decoded by write test
- `+0x00` objMask = 0xff, `+0x04` progMask (input mask selects which records
  are returned; 0xff → 8 records), `+0x08` = 0x01010000.
- Block capacity: 32 records × 60 bytes from offset +60 (1980 = 60 + 32×60).
  With progMask 0xff, records 0..7 instantiate at +60, +120, ... +480
  (stride 60). Each record's first word = 0x1010 (4112), remaining words 0
  at baseline. (R610 layout was 64-byte stride with a mode field — do not
  reuse R610 offsets.)
- **Writable field found: record + 0x04** (signed i32). Write test wrote
  100000..107000 (pattern 100000+1000×record) into records 0..7 at +0x04:
  SET accepted (status 0x0, root), readback exact at +64, +124, +184, +244,
  +304, +364, +424, +484, RESTORE verified CLEAN (memcmp of readback vs
  baseline). Units presumed kHz — confirm by per-record measure differential.
- record + 0x08 .. + 0x18 → status 0x40 (INVALID_STATE): not writable there.
  The rail (voltage) offset fields are NOT at the R610 positions; still to
  find (see §4 step 3).
- Every SET replaces the whole group → always read-modify-write the full
  1980-byte block, preserve the 0x1010 record markers, restore + verify.

### 3.3 Domain / measure map (CLK_MEASURE_FREQ 0x20809006, mask in word 0)
| Mask bit | Domain | Measured under load (baseline) |
|---|---|---|
| 0x1 (bit 0) | GPC | ~3132–3135 MHz |
| 0x2 (bit 1) | XBAR | ~2395–2401 MHz |
| 0x4 (bit 2) | SYS | ~2412–2418 MHz |
| 0x8 (bit 3) | HUB | ~540 MHz |
| 0x10 (bit 4) | MCLK | ~16802 MHz |
| 0x40 (bit 6) | DISP | ~674 MHz |
| 0x100000 (bit 20) | NVD ("Video") | ~978 MHz |
| 0x20 / 0x80 / 0x100 | — | 0x1f (not present) |

Record→domain mapping is presumed record i = domain bit i (0=GPC, 1=XBAR,
2=SYS, ...) — TO CONFIRM (§4 step 1). NVD is bit 20: if records only
instantiate for low bits, a wider progMask input (e.g. 0x1000ff) is needed
to reach the Video/NVD record.

### 3.4 VBIOS offset bounds (nvdriver internal family, 9029/9030/d031)
nvdriver's own boot-offset machinery uses a different, smaller family:
0x2080_9029 GET_INFO (904 B) / 0x2080_9030 GET_CONTROL (1544 B) /
0x2080_d031 SET_CONTROL (1544 B) — GPC + MCLK domains only, GPC offset
×1000 kHz per MHz, MCLK ×500 kHz per effective MHz. Queried live:

- GPC offset bounds: [−1 000 000, +1 000 000] kHz = **±1000 MHz**
- MCLK offset bounds: [−1 000 000, +3 000 000] kHz = **−1000 / +3000 MHz**

Consequences:
- The current `mem_clk_offset_mhz=6000` (+3000 effective) sits exactly AT
  the ceiling. The profile's +3999 MHz memory offset requires raising this
  max — the same "modify the max value" the source profile did on Windows (§5).
- Core offset +247 is well inside ±1000. XBAR/SYS/Video offsets are not
  covered by this family at all — they go through 901b/d01c (§3.2).

---

## 4. Planned steps (remaining work)

1. **Map records → domains.** Per-record differential: write a small pattern
   (e.g. +50 MHz equivalent) into ONE record's +0x04 field, measure the
   matching domain clock (mask bit), restore. Confirm record 1 = XBAR,
   record 2 = SYS. Probe wider progMask inputs to see whether records for
   higher domain bits (NVD = bit 20, needed for Video +420) instantiate.
2. **Confirm units** of the +0x04 field (kHz vs half-MHz) by the same
   measure differential before applying real values.
3. **Find the rail/voltage-offset fields.** Sweep record offsets +0x1c..+0x38
   (and header words) with the same differential technique. Fallbacks: the
   9030/d031 family for NVVDD (GPC rail 0, core −35 mV), other RM voltage
   controls, or LACT PR #1158's R610 field semantics as a guide only.
   Note: XBAR/SYS/NVD share one MSVDD rail — the three voltage offsets
   arbitrate together (LACT PR #1158 note); verify under load, not by
   readback alone.
4. **Build `ocx-setter`** (C, same ioctl scaffolding as write_test.c): apply
   the confirmed profile — clock offsets first (XBAR +489, SYS +472,
   Video +420), verify by measure + stability under inference load, then
   voltage offsets (−12/−10/−8 mV MSVDD, −35 mV NVVDD). Readback-verify
   every write; restore-on-mismatch. Runs as root.
5. **Persistence.** Preferred no-rebuild route: `/etc/systemd/system/ocx.service`
   (oneshot, after nvidia_rs is up — pattern: kovasky's nvidia-xbar.service)
   running ocx-setter at boot. Alternative (cleaner, boot-time, matches the
   existing gpc/mem param style): patch nvidia_rs to add
   xbar/sys/video offset + voltage module params — but the source tree is
   NOT on capella (prebuilt .ko files only,
   `/lib/modules/7.3.8-1-cachyos/updates/nvdriver/`, dated Dec 12), so that
   needs a build elsewhere.
6. **Resolve the 264-vs-247 core offset** (§1 flag) with the user before
   touching the boot param.
7. Re-run the full profile end-to-end, verify `nvidia-smi` + measure deltas,
   leave the box in the applied state only after user confirmation.

---

## 5. Shelved: memory +3,999 MHz (raise the max)

User shelved this; recorded here so it is not lost. The ceiling is real on
this card: 9029 reports MCLK max +3 000 000 kHz (+3000 MHz effective) and
nvdriver clamps strictly to it. Routes, in order of preference:

1. Test whether d01c/d031 accept values beyond the advertised max (cheap —
   the write test scaffolding already exists; out-of-range write + readback
   + measure + restore).
2. Patch nvdriver's clamp (gsp_clk_offset.rs clamps to 9029 bounds) or add
   an override param — needs a driver build (source not on box).
3. Vix route: Panchovix `nvidia-vbios-vix-editor` (edits the VBIOS
   offset-range fields, e.g. `power_max_w`, clock offset ranges) +
   `nvidia-linux-vbios-vix-loader` (loads the edited image in memory at boot,
   no flash). CAVEAT: the stock Linux loader patches the C open kernel
   modules (615.x / 620.70.06), NOT nvidia_rs — would need porting to the
   nvdriver GSP boot path. Editor:
   github.com/Panchovix/nvidia-vbios-vix-editor, loader:
   github.com/Panchovix/nvidia-linux-vbios-vix-loader.

Same Vix route is the likely answer for the voltage min/max limits
(NVVDD 800–1065, MSVDD 870–1065) and the MSVDD overvoltage limit +2 mV —
those are VBIOS-level fields; no runtime RM control for them has been found
yet under nvidia_rs.

---

## 6. Files

### Already on capella (~/xbar-probe/, built and run)
| File | Purpose |
|---|---|
| `xbar_clock_demo.c` / bin | Loong0x00 gist demo (R610 sizes — read-only probe; superseded by 620 sizes) |
| `probe_ids.c` / bin | Control-ID status matrix (0xdeadbeef baseline, measure masks, 9029/9030/d031) |
| `bounds.c` / bin | 9029/9030 dumps + per-domain CLK_MEASURE_FREQ sweep |
| `probe_fam1.c` / bin | 9019/901b at 620 sizes (10800/1980) — proved the read path |
| `write_test.c` / bin | The write test: baseline GET, pattern SET per candidate offset, readback diff, measure, restore + verify. **Run with sudo** (SET needs root) |

Build/run pattern:

    cd ~/xbar-probe
    cc -std=gnu11 -O2 -Wall -Wextra write_test.c -o write_test
    sudo ./write_test            # SET requires root; GET works unprivileged
    nvidia-smi --query-gpu=clocks.gr,clocks.mem,power.draw --format=csv

### Planned additions (not yet installed)
| File | Purpose |
|---|---|
| `~/xbar-probe/ocx-setter.c` / bin | Profile applier (step 4): XBAR/SYS/Video clock offsets, then MSVDD/NVVDD voltage offsets, readback-verified, restore-on-mismatch |
| `/etc/systemd/system/ocx.service` | Boot persistence (step 5, oneshot after nvidia_rs) |
| (optional) Vix editor + loader | Only if the memory-max / voltage-limit route (§5) goes the VBIOS-edit path; loader needs porting to nvidia_rs |

---

## 7. Gotchas (learned the hard way, keep in mind)

- Use 620 sizes (10800/1980/1980). R610 sizes → 0x1f.
- SET requires root (0x1b otherwise). Device nodes are world rw, but the
  driver gates write controls by credentials.
- Offsets shift the domain V/F curve — at idle or under locked clocks they
  do nothing visible; judge by measure under real load (the inference
  server is a convenient load).
- 600 W cap: voltage offsets eat power headroom. Kovasky's finding on a
  capped card: stock voltage + XBAR offset was the sweet spot; +25 mV cost
  clocks. Apply clock offsets first, verify, then voltage.
- MSVDD is shared by XBAR/SYS/NVD — the three voltage offsets arbitrate
  together; a positive offset lowers that domain's clocks, negative raises
  (LACT PR #1158 semantics).
- Always read-modify-write the full 1980-byte block (SET replaces the whole
  group), preserve the 0x1010 record markers, and verify restore by memcmp.
- The Basalt server runs on this GPU — keep test writes transient.
