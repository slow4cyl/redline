# Redline

Command-line tuning for NVIDIA GPUs on Linux. Adjust core, fabric, video and
memory clocks, tune per-domain voltage offsets, and inspect board power and
both voltage rails. Redline also prepares board-specific VBIOS overrides for
limits that the running driver takes from firmware.

The stock-driver Resource Manager (RM) path was tested on an RTX 5090 (GB202)
with NVIDIA's open kernel modules and driver **620.85.02**. On that card, the
stock Linux driver exposes **400–600 W** for board power and **−2,000 to
+6,000 MHz** for the memory offset on the NVML scale. Query your own card
before choosing values.

| Task | Command |
| --- | --- |
| Inspect live board power, memory range and NVVDD/MSVDD | `redline-limits status` |
| Preview or apply a five-domain clock and voltage profile | `load-oc.sh` |
| Set or reset board power or the MCLK offset | `redline-limits power` / `memory` |
| Preview experimental live voltage-limit changes | `redline-limits voltage` |
| Inspect, plan or build a VBIOS override | `redline-limits vbios-fields` / `vbios-plan` / `vbios-build` |
| Check the driver ranges after booting an override | `redline-limits unlock-check` |

## Install and inspect

Use Linux x86-64 with the NVIDIA driver and `nvidia-smi`, Bash for the profile
loader, Python 3.9+ for `redline-limits`, and `make` plus a C compiler for the
RM helpers. Driver libraries supply NVML and NVAPI at runtime. Live writes
need root. The profile loader requests `sudo` automatically.

```sh
git clone https://github.com/slow4cyl/redline.git
cd redline
./install.sh --prefix "$PWD"

./redline-limits status
./load-oc.sh --show
./load-oc.sh --dry-run
```

The installer seeds `oc-profile.conf` from the
[example profile](oc-profile.conf.example) and preserves it on reinstall.
The example was tuned for the reference RTX 5090. Review its offsets before
applying them on your board.

To install the published `main` branch into `~/redline`, use the bootstrap script.

```sh
curl -fsSL https://raw.githubusercontent.com/slow4cyl/redline/main/get.sh | bash
```

Use `--prefix DIR` for a different destination, `--no-build` to skip compiling
helpers, or `--dry-run` to preview the installation. Pass bootstrap options
with `bash -s --`, for example `bash -s -- --prefix ~/redline --no-build`.

## Clock and voltage-offset profiles

Edit `oc-profile.conf` next to `load-oc.sh`, or select another file with
`--config FILE`. The loader parses plain `KEY=VALUE` lines and accepts `#`
comments. It reads three keys per domain.

| Domain | Clock | Rail used in the RTX 5090 example |
| --- | --- | --- |
| `GPC` | Graphics core | Rail 0 (NVVDD) |
| `XBAR` | Fabric crossbar | Rail 1 (MSVDD) |
| `SYS` | System fabric | Rail 1 (MSVDD) |
| `NVD` | Video engine | Rail 1 (MSVDD) |
| `MCLK` | Memory clock | Both offsets set to zero |

Set `<DOMAIN>_FREQ_KHZ` in kHz and `<DOMAIN>_RAIL0_UV` and
`<DOMAIN>_RAIL1_UV` in microvolts. The loader accepts frequencies from
−2,000,000 to +20,000,000 kHz and rail offsets within ±200,000 µV.
These are input checks. The driver and GPU determine the usable range.
XBAR, SYS and NVD share MSVDD on the reference 5090.

```sh
./load-oc.sh --set xbar=475000,0,-12000 --dry-run
```

Repeat `--set domain=freq[,rail0[,rail1]]` to override several domains for one
run. Omitted rails keep their configured values. Run `./load-oc.sh` to apply
the saved profile, or omit `--dry-run` from the override command to apply it
for this run. Each apply writes all five domains and prints their control
readback. `--disable` zeroes the five domains' clock and rail offsets.

## Live power, memory and rail limits

`status` shows measured board draw, requested and enforced caps, the memory
offset range, and voltage telemetry for both rails where available. Use
`--gpu` before the subcommand to select a board by UUID or PCI address for
power and status. Voltage control and rail telemetry require one visible
NVIDIA GPU. The MCLK setter also requires that GPU to be at `/dev/nvidia0`.

### Board power and memory

```sh
./redline-limits power --watts 600 --dry-run
./redline-limits memory --mhz 6000 --dry-run
./redline-limits unlock-check --watts 600 --memory-mhz 6000
```

After reviewing a preview, run the same command with `sudo` and omit
`--dry-run` to apply it. Both setters use the active driver range. The power
setter checks the requested cap and reports the enforced cap on readback.
The memory setter checks the MCLK control record and preserves its rail
offsets. A later profile apply writes the profile's MCLK value.

Memory units matter when moving between tools. On the reference Blackwell
card, `memory --mhz 6000` uses the same Redline offset as
`MCLK_FREQ_KHZ=6000000` and corresponds to **3,000 MHz in the Vix clock
table**. Use the NVML scale for `unlock-check --memory-mhz` and
`vbios-build --memory-max-mhz`.

| Restore | Command |
| --- | --- |
| Driver-default board power | `sudo ./redline-limits power --reset` |
| Zero MCLK frequency offset | `sudo ./redline-limits memory --reset` |
| Zero all profile clock and rail offsets | `./load-oc.sh --disable` |

### Experimental runtime voltage limits

The profile's rail offsets shift per-domain voltage requests. The
`voltage` subcommand edits the rail limit controls through private NVAPI
calls. It accepts both NVVDD and MSVDD in millivolts.

| Field | Meaning |
| --- | --- |
| `rel` | Reliability ceiling |
| `alt` | Alternate operating ceiling |
| `ov` | Overvoltage limit |
| `vmin` | Minimum voltage |

```sh
./redline-limits voltage --offset-mv nvvdd.rel=-5 --offset-mv msvdd.rel=-55 --dry-run
./redline-limits voltage --limit-mv nvvdd.rel=1040 --dry-run
```

`--offset-mv` sets the signed stored offset. `--limit-mv` calculates an offset
from a target absolute limit. Repeat one form to edit multiple fields in a
request. Save the original offsets from `status` for restoration. On the
reference card, the original MSVDD REL offset reads **−50 mV**.

The writer checks both the control record and the reported absolute limits.
On a mismatch it attempts to restore the original state. Live reads and
previews were tested on the RTX 5090. Voltage writes and stability under
load still need hardware validation.

## Build a VBIOS override

Use a complete stock ROM matching the board subsystem and BIOS mode, plus
the [Vix Editor CLI](https://github.com/Panchovix/nvidia-vbios-vix-editor).
`--match-live` compares the ROM's PCI device ID and VBIOS version against the
selected GPU. Confirm the board subsystem and BIOS mode from the ROM source.

1. List the available fields, units, and editability.

   ```sh
   ./redline-limits vbios-fields stock.rom --match-live --editor /path/to/vix-editor/nvbios
   ```

2. Preview the edits, then build into a new output directory. The example
   uses the 850 W and +7,998 MHz ceilings that were verified in a synthetic
   RTX 5090 payload.

   ```sh
   ./redline-limits vbios-plan stock.rom --match-live --editor /path/to/vix-editor/nvbios \
     --power-max-w 850 --memory-max-mhz 7998

   ./redline-limits vbios-build stock.rom --match-live --editor /path/to/vix-editor/nvbios \
     --power-max-w 850 --memory-max-mhz 7998 --output extended-5090
   ```

3. Point the [Linux Vix Loader](https://github.com/Panchovix/nvidia-linux-vbios-vix-loader)
   at `extended-5090/loader.bin` for the matching GPU. It loads the payload
   into driver memory at boot and keeps the normal boot entry as a fallback.
   Redline also saves `edited.rom` and the Vix manifests alongside the payload.

4. Boot the override entry and check the active driver ranges. A successful
   check confirms that both requested values fit the reported ranges.

   ```sh
   ./redline-limits unlock-check --watts 850 --memory-mhz 7998
   ./redline-limits status
   ```

Use repeatable `--set FIELD=VALUE` for other Vix fields supported by your ROM.

| Control | Example fields | Unit |
| --- | --- | --- |
| Board power range and default | `power_min_w`, `power_default_w`, `power_max_w` | W |
| Board input current | `input_current_*_ma` | mA |
| Rail output overcurrent protection (OCP) | `nvvdd_output_ocp_*_ma`, `msvdd_output_ocp_*_ma` | mA |
| Rail voltage equations and floors | `nvvdd_*_mv`, `msvdd_*_mv` | mV |
| Experimental voltage behavior | `nvvdd_rel_alt_follow_ov`, `runtime_voltage_offsets` | flags |

If the image contains experimental voltage hooks, the build exports
`vfe-layout.json` for a compatible runtime tool. Live OCP and VFE writes
remain outside Redline's current CLI.

The stock 5090 ranges and the offline payload build were verified separately.
The example override has yet to be verified on the physical card. Firmware
acceptance, enforced power, and sustained clocks are separate checks. Higher
ceilings can exceed the limits of the card, connector, or cooling hardware.
See the [Vix field reference](https://github.com/Panchovix/nvidia-vbios-vix-editor/blob/main/docs/extended-fields.md)
for board input, rail OCP, and voltage field behavior.

## Diagnostics and development

```sh
make -C xbar-probe
./xbar-probe/stock_dump
./xbar-probe/ocx_set_stock --read-memory
./xbar-probe/nvapi_volt_dump
```

`stock_dump` reads the RM domain records and measurements.
`--read-memory` returns the active MCLK control in kHz.
`nvapi_volt_dump` prints raw NVAPI rail data. Confirm performance and
stability under your workload after reviewing control readback.

The stock RM helpers use 64-byte domain records. The older `nvdriver` probes
in `xbar-probe/` target a different, 60-byte layout. An exploratory nonzero
mode write stalled the GSP on the test card. The current setter uses mode 0.
The [original tuning notes](docs/ocx.md) and
[RM protocol and recovery notes](docs/xocd2.md) record the earlier
experiments. Optional CUDA diagnostics build with `make -C xbar-probe cuda`.

## Credits and license

Redline grew out of tuning the same RTX 5090 with
[mVolt+](https://github.com/b00nz/mVolt) on Windows. The RM tooling builds on
Loong0x00's [XBAR work](https://github.com/ilya-zlobintsev/LACT/issues/1147)
and the LACT [NVAPI clock-domain work](https://github.com/ilya-zlobintsev/LACT/pull/1266).
Panchovix's Vix tools provide firmware editing and loading.

[MIT](LICENSE)
