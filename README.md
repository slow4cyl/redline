# redline

Per-domain clock + voltage-rail offsets for NVIDIA GPUs on Linux. Productizes
a confirmed Windows RTX 5090 overclock profile (source: driver 617.42 rig,
profile "asdf") into a config-driven Linux tool: five clock domains, each
with a frequency offset (kHz) and two voltage-rail offsets (µV), applied
through the private GSP-RM clock-control family. Verified on RTX 5090
(Gb202) with the stock NVIDIA 620 driver branch; nvdriver-era history is
documented below.

## What you get

- **`load-oc.sh`** — the applier: five domains (GPC/XBAR/SYS/NVD/MCLK),
  config-file driven, range-validated, dry-run capable, with control
  readback + MSVDD rail window + current clocks after every apply.
- **`oc-profile.conf`** — the profile values (seeded from the shipped
  example: the current capella tuning).
- **`xbar-probe/`** — the diagnostics kit: stock-geometry setter/readback
  helpers, the MSVDD voltage-window tools, and the historical nvdriver-era
  probes that mapped the private RM family (sources + Makefile).
- **`docs/`** — the two phase records: the confirmed profile and the
  mechanics/GSP-wedge write-ups.
- **`get.sh` + `install.sh`** — the one-line bootstrap and its installer.

## What it unlocks

The confirmed profile (replicated 2026-12-13):

| domain | clock offset | rail | voltage offset |
|---|---|---|---|
| GPC (core) | +247 MHz | rail0 = NVVDD | −35 mV (capella now runs −38 mV) |
| XBAR (fabric crossbar) | +489 MHz | rail1 = MSVDD | −12 mV |
| SYS (fabric system) | +472 MHz | rail1 = MSVDD | −10 mV |
| NVD (video) | +420 MHz | rail1 = MSVDD | −8 mV |
| MCLK (memory) | +3,000 MHz effective | — | — |

plus voltage windows: NVVDD 800–1065 mV, MSVDD 870–1065 mV, MSVDD
overvoltage limit +2 mV. Memory +3,999 (the Windows value) is SHELVED: the
VBIOS ceiling is +3,000.

Units note: MCLK's config value 6,000,000 kHz yields **+3,000 MHz
effective** — the 2:1 GDDR7 convention carries into the RM domain. Frequencies
are kHz offsets, rails are microvolts; the config loader validates ranges
(freq −2,000,000..20,000,000 kHz, rails ±200,000 µV) before touching the
driver.

Observed on capella (the box this was built on): core 3127 MHz under load
(nvdriver era), memory 16801 vs the natural 13801 ceiling, stability =
byte-identical greedy probes at 417 W / 59 °C sustained, clean deep-idle DVFS.

Power reality: the 600 W cap binds sustained heavy workloads BEFORE the
clocks do; voltage offsets eat headroom — **clocks first, voltages second**.
MSVDD is shared by XBAR/SYS/NVD: those three offsets arbitrate together.
Offsets shift the V/F curves — they are invisible at idle or locked clocks;
judge under real load.

## How it works

- **The private RM control family** (not defined in the 620 public headers —
  mapped empirically; see `docs/xocd2.md`; independently corroborated by a
  published utility on a different Blackwell card and driver generation —
  see Credits):
  `GET_INFO 0x20809019`, `GET_CONTROL 0x2080901b` and
  `SET_CONTROL 0x2080d01c`. Slot order from GET_INFO: 0=GPC, 1=XBAR,
  2=MCLK, 3=SYS, 4=NVD/Video, 7=DISP. SET replaces the WHOLE record group —
  read-modify-write, preserve the 0x1010 markers, restore + memcmp verify.
  SET needs root; GET works unprivileged (the device nodes are world-rw).
- **Record geometry is driver-dependent**: the nvdriver path carried 60-B
  records (10,800-B info / 1,980-B control blocks); the stock 620 branch
  uses 64-B records (R610 geometry: 12,336-B info / 2,108-B control).
  The stock helpers (`ocx_set_stock`, `stock_dump`) target the stock
  geometry; the nvdriver-era probes (`inspect`, `probe2`, …) answer
  0x1f on stock — they are historical, valid on the nvdriver path only.
- **Status 0 + readback echo does NOT prove hardware effect — measure.**
  XBAR/SYS deltas are the observable; the GPC measure value is not the core
  clock (use `nvidia-smi clocks.gr`). Known statuses: 0x0 OK, 0x1b
  INSUFFICIENT_PERMISSIONS, 0x40 INVALID_STATE, 0x1f INVALID_ARGUMENT,
  0x25 INVALID_DATA, 0x55 NOT_READY, 0x65 TIMEOUT.
- **DANGER:** a `mode=1` write at record+0x08 WEDGED GSP-RM on this hardware
  (clocks collapse, then 0x65/0x55; recovery = reboot). The incident is
  written up in `docs/xocd2.md` §0 — read it before experimenting. The
  published set_xbar utility zeroes the mode field before every SET —
  mode=0 is the safe write path.
- **load-oc.sh** wraps all of this: a config file loaded as plain KEY=VALUE
  (never executed), per-domain validation, `--dry-run`, `--show`,
  `--disable`, per-domain `--set` overrides, and after every apply: control
  readback (`stock_dump`), the MSVDD rail window (`nvapi_volt_dump`), and
  current clocks (`nvidia-smi`). Root is needed only when writing (the
  script re-execs itself under sudo); `--show`/`--dry-run` are root-free.

## Prerequisites

- Linux x86_64 with an NVIDIA driver loaded (verified on the stock 620
  branch; the nvdriver path is historical — see History & docs).
- Root for applying (`load-oc.sh` re-execs under sudo); `--show` and
  `--dry-run` run unprivileged.
- `cc` to build the helper binaries (the installer does it; `make` works
  too). The CUDA helpers (`cuinit`, `load`) need nvcc — optional.
- The device nodes (`/dev/nvidiactl`, `/dev/nvidia0`) world-rw — the
  default on drivered systems.

## Quick start

One line — fetches the kit and runs the installer (copies `load-oc.sh` +
the diagnostics kit into `~/redline`, seeds the config from the example,
and builds the helpers with `cc`):

```sh
curl -fsSL https://raw.githubusercontent.com/slow4cyl/redline/main/get.sh | bash
```

Installer flags pass after `--` (e.g. `... | bash -s -- --prefix DIR --no-build`).
Prefer to read or fork first? Clone the repo and run `./install.sh`.

Then:

```sh
~/redline/load-oc.sh --show          # effective values (no root)
~/redline/load-oc.sh                 # apply the profile (sudo)
~/redline/load-oc.sh --disable       # back to stock
```

Per-domain overrides without editing the config (frequency kHz, rails µV):

```sh
~/redline/load-oc.sh --set gpc=260000,-30000,0 --set xbar=500000,0,-10000
```

Install options: `--prefix DIR` (default `~/redline`), `--no-build` (skip
the helper build), `--dry-run` (print the plan, change nothing). Re-runs
keep an existing `oc-profile.conf` untouched.

## The config file

`oc-profile.conf` sits next to `load-oc.sh` (seeded from
`oc-profile.conf.example` = the current capella tuning). The shipped example:

```
GPC_FREQ_KHZ=247000   GPC_RAIL0_UV=-38000  GPC_RAIL1_UV=0
XBAR_FREQ_KHZ=464000  XBAR_RAIL0_UV=0      XBAR_RAIL1_UV=-12000
SYS_FREQ_KHZ=438000   SYS_RAIL0_UV=0       SYS_RAIL1_UV=-10000
NVD_FREQ_KHZ=400000   NVD_RAIL0_UV=0       NVD_RAIL1_UV=-8000
MCLK_FREQ_KHZ=6000000 MCLK_RAIL0_UV=0      MCLK_RAIL1_UV=0
```

That is capella's post-swap retune (2026-12-13, stock driver): the fabric
domains sit below the untouched Windows-profile values (XBAR 464 vs 489, SYS
438 vs 472, NVD 400 vs 420) and the core rail is −38 mV vs the profile's
−35 mV. The script's built-in defaults (used when no config exists) are the
untouched Windows values. Edit the file, run `load-oc.sh`.

## Diagnostics kit (`xbar-probe/`)

| tool | what it does |
|---|---|
| `ocx_set_stock` | the setter load-oc.sh calls: `<gpc\|xbar\|mclk\|sys\|nvd> <freq_khz> <rail0_uv> <rail1_uv>` — STOCK geometry (64-B records) |
| `stock_dump` | read-only control-block readback, stock geometry (the `rec[0..4]` lines load-oc prints) |
| `nvapi_volt_dump` / `nvapi_volt_probe` / `nvapi_volt_test` | MSVDD rail window (min/live/max/OV) via dlopen'd libnvidia-api — driver-agnostic |
| `inspect`, `probe2`, `probe_fam1`, `probe_ids`, `write_test`, `bounds`, `diff_test`, `xbar_clock_demo` | the NVDRIVER-era mechanics probes (60-B record geometry) — they answer 0x1f on the stock branch; kept as the historical map of the family |
| `cuinit`, `load` | CUDA helpers (`make cuda`, needs nvcc) — `load` is the no-CUDA-app load proxy alternative |

Build: `make` (plain cc; 11 tools). The nvapi_* tools need
`libnvidia-api.so.1` present at RUNTIME (any drivered system), not at build
time.

## History & docs

- `docs/ocx.md` — phase 1 (2026-12-13): the confirmed profile, the
  264-vs-247 boot-param discrepancy flag, what was already live.
- `docs/xocd2.md` — phase 2 handoff: the probe mechanics, the GSP-wedge
  incident, next steps. Its "CURRENT BOX STATE" section is stale history
  (written mid-incident); the protocol facts stand.
- Driver lineage: both docs predate capella's 2026-12-13 evening swap to
  the stock NVIDIA 620 branch. `load-oc.sh` + `ocx_set_stock` target the
  stock path. The nvdriver-era boot-param offsets (`gpc_clk_offset_mhz`,
  `mem_clk_offset_mhz`, 2:1 units, load-time-only, reboot-gated) are a
  SEPARATE mechanism — nvdriver only, and inert on stock.

## Credits

The source Windows profile (v0.50.9, RTX 5090 rig, profile "asdf"); the
2026-12-13 OpenCode + Hermes probing sessions that mapped the private RM
family; NVAPI per-domain delta semantics reference (LACT PR #1266);
persistence-unit pattern (kovasky's nvidia-xbar.service). The XBAR-via-
ioctl lineage: Loong0x00's demo (the gist this kit's `xbar-probe/
xbar_clock_demo.c` descends from; authored for driver 610 + RTX 5090),
discussed in LACT issue #1147, published in Kovasky Buezo's "NVIDIA XBAR
Overclocking on Linux" (set_xbar.c — same control family, record geometry
and field offsets as mapped here, verified on an RTX 5060 across drivers
595/610, incl. the rail-index guidance: rail 1 = MSVDD for 5070…5090).

## License

MIT — see LICENSE.
