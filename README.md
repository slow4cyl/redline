# redline

Per-domain clock + voltage-rail offsets for NVIDIA GPUs on Linux — a
config-driven alternative to Windows-only GUI overclockers, talking to the
GPU's Resource Manager directly. Five clock domains, each independently
tunable. Verified on RTX 5090 (Gb202, stock NVIDIA 620 driver branch);
the nvdriver-era history is documented below.

## Features

- **Five tunable domains** — GPC (core), XBAR (fabric crossbar), SYS
  (fabric system), NVD (video), MCLK (memory) — each with its own frequency
  offset.
- **Voltage-rail offsets per domain** — NVVDD (rail0) and MSVDD (rail1),
  in microvolts.
- **Config-file driven** — `oc-profile.conf`, plain KEY=VALUE (parsed,
  never executed), seeded from a shipped example. Edit, run, done.
- **CLI overrides** — per-domain `--set` without ever touching the file.
- **Safety rails** — range validation before the driver is touched,
  `--dry-run`, `--show`, `--disable` (back to stock).
- **Verification after every apply** — control-block readback, MSVDD rail
  window (min/live/max/overvoltage), current clocks/power/temperature.
- **Root only when writing** — `--show` and `--dry-run` run unprivileged.
- **Diagnostics kit included** — setter/readback helpers, voltage-window
  tools, and the historical probes that mapped the control family
  (sources + Makefile).
- **One-line install** — no dependencies beyond `cc` and a drivered system.
- **Documented failure modes** — the GSP-wedge incident and the safe write
  pattern are written up, not rediscovered.

## What you can modify

| domain | what it controls | frequency | voltage rails |
|---|---|---|---|
| GPC | core clock | offset, kHz | rail0 = NVVDD |
| XBAR | fabric crossbar bandwidth | offset, kHz | rail1 = MSVDD |
| SYS | fabric system clock | offset, kHz | rail1 = MSVDD |
| NVD | video engine | offset, kHz | rail1 = MSVDD |
| MCLK | memory | offset, kHz — 2:1 convention: 6,000,000 kHz = +3,000 MHz effective | — |

Config keys: `<DOMAIN>_FREQ_KHZ`, `<DOMAIN>_RAIL0_UV`, `<DOMAIN>_RAIL1_UV`
(15 keys — the format lives in `oc-profile.conf.example`; the shipped values
are a starting point, not a ceiling).

Validation ranges, enforced before the driver is touched: frequency
−2,000,000..20,000,000 kHz; rails ±200,000 µV.

Rules of the road:

- Offsets shift the V/F curves — invisible at idle or locked clocks.
  Judge under real load.
- The power cap binds sustained heavy workloads BEFORE the clocks do;
  voltage offsets eat headroom — **clocks first, voltages second**.
- MSVDD is shared by XBAR/SYS/NVD: those three offsets arbitrate together.
- Rail choice is card-specific: published guidance is rail 0 for 5060-class
  cards, rail 1 (MSVDD) for 5070…5090 — capella's 5090 follows the latter.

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
  current clocks (`nvidia-smi`).

## Why these domains matter

- XBAR is the interconnect between the compute blocks, memory and external
  interfaces — raising its clock raises that bandwidth. External Blackwell
  measurements (RTX 5060, Gravitymark) show +0.5–1.3% per +100 MHz step,
  degrading past ~+300 MHz (interconnect timing / ECC retries): the domain
  does real work, up to a point.
- Stability bar met on capella: byte-identical greedy inference probes
  under sustained load, clean deep-idle DVFS, no throttling collapse —
  the standard an offset regime has to pass before it counts.
- The power trade is the whole game: under a cap, positive voltage offsets
  LOSE score (published 5060 data: +10 and +25 mV both regress against
  stock voltage); offsets-without-voltage win. That is the physics behind
  the shipped tuning's fabric undervolts.

## The config file

`oc-profile.conf` sits next to `load-oc.sh`. The installer seeds it from
`oc-profile.conf.example` (the current capella tuning) when none exists;
re-runs never touch an existing file.

Format — plain KEY=VALUE, one per line, `#` comments allowed; the loader
parses without executing:

```
GPC_FREQ_KHZ / GPC_RAIL0_UV / GPC_RAIL1_UV
XBAR_FREQ_KHZ / XBAR_RAIL0_UV / XBAR_RAIL1_UV
SYS_FREQ_KHZ / SYS_RAIL0_UV / SYS_RAIL1_UV
NVD_FREQ_KHZ / NVD_RAIL0_UV / NVD_RAIL1_UV
MCLK_FREQ_KHZ / MCLK_RAIL0_UV / MCLK_RAIL1_UV
```

Units: frequencies in kHz offsets, rails in µV (see What you can modify
for the MCLK 2:1 convention and the validation ranges). Edit the file,
then run `load-oc.sh`. For one-offs, skip the file entirely:

```sh
load-oc.sh --set xbar=475000,0,-12000
```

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
