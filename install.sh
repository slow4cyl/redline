#!/usr/bin/env bash
# install.sh — deploy load-oc.sh, redline-limits and the xbar-probe helpers.
#
# Usage:
#   ./install.sh [--prefix DIR] [--no-build] [--dry-run]
#
# Default prefix: ~/redline. Copies load-oc.sh + xbar-probe/ (sources + Makefile),
# seeds oc-profile.conf from the shipped example (capella-tuned profile)
# when none exists, and builds the helper binaries with cc when available
# (11 plain-C tools; the two CUDA helpers build separately: make cuda).
set -euo pipefail

PREFIX="$HOME/redline"
BUILD=1
DRY=0
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

die()  { printf 'redline-install: ERROR: %s\n' "$*" >&2; exit 1; }
info() { printf 'redline-install: %s\n' "$*"; }

while [ $# -gt 0 ]; do
  case "$1" in
    --prefix)   PREFIX="${2:-}"; shift 2 ;;
    --no-build) BUILD=0; shift ;;
    --dry-run)  DRY=1; shift ;;
    -h|--help)  sed -n '2,10p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) die "unknown option: $1 (see --help)" ;;
  esac
done

info "plan: tool directory -> $PREFIX (load-oc.sh + redline-limits + xbar-probe + oc-profile.conf)$([ "$BUILD" -eq 1 ] && printf ', build helpers with cc')"
[ "$DRY" -eq 1 ] && exit 0

mkdir -p "$PREFIX/xbar-probe"
if [[ ! "$HERE" -ef "$PREFIX" ]]; then
  cp "$HERE/load-oc.sh" "$HERE/redline-limits" "$PREFIX/"
  cp "$HERE"/xbar-probe/*.c "$HERE"/xbar-probe/*.cu "$HERE"/xbar-probe/Makefile "$PREFIX/xbar-probe/"
fi
chmod +x "$PREFIX/load-oc.sh" "$PREFIX/redline-limits"
if [ ! -f "$PREFIX/oc-profile.conf" ]; then
  cp "$HERE/oc-profile.conf.example" "$PREFIX/oc-profile.conf"
  info "seeded $PREFIX/oc-profile.conf from the example (capella-tuned profile)"
else
  info "keeping existing $PREFIX/oc-profile.conf"
fi
if [ "$BUILD" -eq 1 ]; then
  if command -v cc >/dev/null 2>&1; then
    make -C "$PREFIX/xbar-probe" || info "WARNING: helper build failed — applying needs ocx_set_stock + stock_dump; rebuild: make -C $PREFIX/xbar-probe"
  else
    info "WARNING: no cc found — helpers not built; applying needs them (build: make -C $PREFIX/xbar-probe)"
  fi
fi
info "done. usage:"
info "  $PREFIX/load-oc.sh --show        # effective values (no root)"
info "  $PREFIX/load-oc.sh               # apply the profile (sudo)"
info "  $PREFIX/load-oc.sh --disable     # back to stock"
info "  $PREFIX/redline-limits status    # power and both voltage rails"
