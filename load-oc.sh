#!/usr/bin/env bash
# load-oc.sh - apply or disable the RTX 5090 OC profile on capella (stock NVIDIA 620).
#
# Values live in oc-profile.conf next to this script. Edit that file, then run:
#   ./load-oc.sh
#
# Examples:
#   ./load-oc.sh --show
#   ./load-oc.sh --dry-run
#   ./load-oc.sh --set gpc=260000,-30000,0 --set xbar=500000,0,-10000
#   ./load-oc.sh --disable
#
# Frequency values are kHz offsets. Rail values are microvolts.
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
CONFIG="$SCRIPT_DIR/oc-profile.conf"
XDIR="$SCRIPT_DIR/xbar-probe"
SET="$XDIR/ocx_set_stock"
DUMP="$XDIR/stock_dump"
VOLT="$XDIR/nvapi_volt_dump"

usage() {
  cat <<'EOF'
Usage: load-oc.sh [options]

  -c, --config FILE   Load values from FILE (default: oc-profile.conf)
      --set SPEC      Override one domain (repeatable):
                        gpc=247000,-35000,0
                        xbar=489000,0,-12000
                        sys=472000,0,-10000
                        nvd=420000,0,-8000
                        mclk=6000000,0,0
                      Frequency in kHz, rails in uV. Omitted rails keep config values.
      --disable       Set every clock/voltage offset to 0 (stock).
      --show          Print the effective values and exit.
  -n, --dry-run       Print what would be applied, change nothing.
  -h, --help          Show this help.
EOF
}

# Root is needed only when actually writing.
NEED_ROOT=1
for a in "$@"; do
  case "$a" in
    --show|--dry-run|-n|--help|-h) NEED_ROOT=0 ;;
  esac
done
if [[ $NEED_ROOT -eq 1 && ${EUID} -ne 0 ]]; then
  exec sudo -- "$0" "$@"
fi

# Defaults (the confirmed profile).
GPC_FREQ_KHZ=247000;  GPC_RAIL0_UV=-35000;  GPC_RAIL1_UV=0
XBAR_FREQ_KHZ=489000; XBAR_RAIL0_UV=0;      XBAR_RAIL1_UV=-12000
SYS_FREQ_KHZ=472000;  SYS_RAIL0_UV=0;       SYS_RAIL1_UV=-10000
NVD_FREQ_KHZ=420000;  NVD_RAIL0_UV=0;       NVD_RAIL1_UV=-8000
MCLK_FREQ_KHZ=6000000; MCLK_RAIL0_UV=0;     MCLK_RAIL1_UV=0

DISABLE=0
DRY_RUN=0
SHOW=0
declare -A OV=()

while [[ $# -gt 0 ]]; do
  case "$1" in
    -c|--config)
      [[ $# -ge 2 ]] || { echo "error: $1 needs a file" >&2; exit 2; }
      CONFIG="$2"; shift 2 ;;
    --set)
      [[ $# -ge 2 ]] || { echo "error: $1 needs domain=freq[,rail0[,rail1]]" >&2; exit 2; }
      arg="$2"; shift 2
      domain="${arg%%=*}"
      vals="${arg#*=}"
      [[ "$domain" != "$arg" ]] || { echo "error: bad --set '$arg'" >&2; exit 2; }
      case "$domain" in
        gpc|xbar|sys|nvd|mclk) ;;
        *) echo "error: unknown domain '$domain'" >&2; exit 2 ;;
      esac
      IFS=',' read -r f r0 r1 <<< "$vals"
      up="${domain^^}"
      [[ -n "${f:-}"  ]] && OV["${up}_FREQ_KHZ"]="$f"
      [[ -n "${r0:-}" ]] && OV["${up}_RAIL0_UV"]="$r0"
      [[ -n "${r1:-}" ]] && OV["${up}_RAIL1_UV"]="$r1"
      ;;
    --disable) DISABLE=1; shift ;;
    --show) SHOW=1; shift ;;
    -n|--dry-run) DRY_RUN=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) echo "error: unknown option '$1'" >&2; usage >&2; exit 2 ;;
  esac
done

# Create the editable config on first run.
if [[ ! -f "$CONFIG" ]]; then
  cat > "$CONFIG" <<'EOF'
# RTX 5090 OC profile for capella (stock NVIDIA 620).
# Frequency values are kHz offsets. Rail values are microvolts.
# GPC uses rail0 = NVVDD. XBAR/SYS/NVD use rail1 = MSVDD.
# After editing, run: /home/goose/load-oc.sh
# To reset everything to stock: /home/goose/load-oc.sh --disable

GPC_FREQ_KHZ=247000
GPC_RAIL0_UV=-35000
GPC_RAIL1_UV=0

XBAR_FREQ_KHZ=489000
XBAR_RAIL0_UV=0
XBAR_RAIL1_UV=-12000

SYS_FREQ_KHZ=472000
SYS_RAIL0_UV=0
SYS_RAIL1_UV=-10000

NVD_FREQ_KHZ=420000
NVD_RAIL0_UV=0
NVD_RAIL1_UV=-8000

MCLK_FREQ_KHZ=6000000
MCLK_RAIL0_UV=0
MCLK_RAIL1_UV=0
EOF
  chown "$(stat -c %U "$SCRIPT_DIR"):$(stat -c %G "$SCRIPT_DIR")" "$CONFIG" 2>/dev/null || true
  echo "created default config: $CONFIG"
fi

# Load KEY=VALUE lines without executing the file.
trim() { local s="$1"; s="${s#"${s%%[![:space:]]*}"}"; s="${s%"${s##*[![:space:]]}"}"; printf '%s' "$s"; }
while IFS= read -r line || [[ -n "$line" ]]; do
  line="${line%%#*}"
  [[ "$line" == *=* ]] || continue
  key="$(trim "${line%%=*}")"
  value="$(trim "${line#*=}")"
  [[ -n "$key" ]] || continue
  case "$key" in
    GPC_FREQ_KHZ|GPC_RAIL0_UV|GPC_RAIL1_UV|\
    XBAR_FREQ_KHZ|XBAR_RAIL0_UV|XBAR_RAIL1_UV|\
    SYS_FREQ_KHZ|SYS_RAIL0_UV|SYS_RAIL1_UV|\
    NVD_FREQ_KHZ|NVD_RAIL0_UV|NVD_RAIL1_UV|\
    MCLK_FREQ_KHZ|MCLK_RAIL0_UV|MCLK_RAIL1_UV)
      printf -v "$key" '%s' "$value"
      ;;
    *) echo "warning: ignoring unknown config key '$key'" >&2 ;;
  esac
done < "$CONFIG"

# Command-line overrides win over the file.
for key in "${!OV[@]}"; do
  printf -v "$key" '%s' "${OV[$key]}"
done

if [[ $DISABLE -eq 1 ]]; then
  for d in GPC XBAR SYS NVD MCLK; do
    printf -v "${d}_FREQ_KHZ" '%s' 0
    printf -v "${d}_RAIL0_UV" '%s' 0
    printf -v "${d}_RAIL1_UV" '%s' 0
  done
fi

# Validate every value before touching the driver.
check_int() {
  local name="$1" val="$2"
  [[ "$val" =~ ^-?[0-9]+$ ]] || { echo "error: $name='$val' is not an integer" >&2; exit 2; }
}
for d in GPC XBAR SYS NVD MCLK; do
  f="${d}_FREQ_KHZ"; r0="${d}_RAIL0_UV"; r1="${d}_RAIL1_UV"
  check_int "$f" "${!f}"; check_int "$r0" "${!r0}"; check_int "$r1" "${!r1}"
  (( ${!f} >= -2000000 && ${!f} <= 20000000 )) || { echo "error: $f out of range" >&2; exit 2; }
  for r in "$r0" "$r1"; do
    (( ${!r} >= -200000 && ${!r} <= 200000 )) || { echo "error: $r out of range (+-200000 uV)" >&2; exit 2; }
  done
done

if [[ $SHOW -eq 1 ]]; then
  printf '%-6s %12s %12s %12s\n' DOMAIN FREQ_KHZ RAIL0_UV RAIL1_UV
  for d in GPC XBAR SYS NVD MCLK; do
    f="${d}_FREQ_KHZ"; r0="${d}_RAIL0_UV"; r1="${d}_RAIL1_UV"
    printf '%-6s %12s %12s %12s\n' "$d" "${!f}" "${!r0}" "${!r1}"
  done
  exit 0
fi

for f in "$SET" "$DUMP"; do
  [[ -x "$f" ]] || { echo "error: missing helper $f" >&2; exit 1; }
done

apply() {
  local domain="$1"
  local up="${domain^^}"
  local f="${up}_FREQ_KHZ" r0="${up}_RAIL0_UV" r1="${up}_RAIL1_UV"
  echo ">>> $domain freq=${!f}kHz rail0=${!r0}uV rail1=${!r1}uV"
  [[ $DRY_RUN -eq 1 ]] && return 0
  "$SET" "$domain" "${!f}" "${!r0}" "${!r1}"
}

if [[ $DISABLE -eq 1 ]]; then
  echo "== disabling OC: zeroing every offset =="
elif [[ $DRY_RUN -eq 1 ]]; then
  echo "== dry run: would apply =="
else
  echo "== applying clock/voltage offsets =="
fi

for d in gpc xbar sys nvd mclk; do
  apply "$d"
done

if [[ $DRY_RUN -eq 0 ]]; then
  echo
  echo "== control readback =="
  "$DUMP" | grep -E 'rec\[ *[0-4]\]'

  if [[ -x "$VOLT" ]]; then
    echo
    echo "== MSVDD rail window (min / live / max / OV) =="
    "$VOLT" | awk '
      /=== STATUS v1/ { in_status = 1; next }
      in_status && /rail1 @/ {
        print
        for (i = 0; i < 3; i++) { getline; print }
        exit
      }
    '
  fi

  echo
  echo "== current clocks =="
  nvidia-smi --query-gpu=clocks.gr,clocks.mem,power.draw,pstate --format=csv,noheader
  if [[ $DISABLE -eq 1 ]]; then
    echo "OC disabled (all offsets zero)"
  else
    echo "profile loaded"
  fi
fi
