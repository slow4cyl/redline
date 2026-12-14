#!/usr/bin/env bash
# get.sh — one-line bootstrap: fetch redline, run its installer.
#
#   curl -fsSL https://raw.githubusercontent.com/slow4cyl/redline/main/get.sh | bash
#
# Installer flags pass through after `--` (see install.sh --help).
set -euo pipefail
TARBALL="https://codeload.github.com/slow4cyl/redline/tar.gz/refs/heads/main"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
printf 'redline-get: fetching the kit (tarball of main)...\n'
curl -fsSL "$TARBALL" | tar xzf - -C "$TMP" --strip-components=1
[ -f "$TMP/install.sh" ] || { printf 'redline-get: ERROR: install.sh missing from the tarball\n' >&2; exit 1; }
printf 'redline-get: running install.sh %s\n' "$*"
bash "$TMP/install.sh" "$@"
