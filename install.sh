#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PREFIX=""
NO_SDL=0
UNINSTALL=0

usage() {
  cat <<EOF
ClawMotion Installer

Usage:
  ./install.sh [options]

Options:
  --prefix=DIR   Install binary to DIR/bin (default: /usr/local if writable, else ~/.local)
  --tui, --no-sdl Build without SDL2 GUI (pure ANSI Terminal Studio backend)
  --uninstall    Remove installed clawmotion binary
  -h, --help     Show this help message
EOF
}

for arg in "$@"; do
  case "$arg" in
    --prefix=*) PREFIX="${arg#*=}" ;;
    --tui|--no-sdl) NO_SDL=1 ;;
    --uninstall) UNINSTALL=1 ;;
    -h|--help) usage; exit 0 ;;
    *) echo "Unknown option: $arg" >&2; usage; exit 1 ;;
  esac
done

# Pick default install prefix
if [ -z "$PREFIX" ]; then
  if [ -w "/usr/local/bin" ] || [ "$(id -u)" -eq 0 ]; then
    PREFIX="/usr/local"
  else
    PREFIX="$HOME/.local"
  fi
fi

if [ "$UNINSTALL" -eq 1 ]; then
  make -C "$SCRIPT_DIR" PREFIX="$PREFIX" uninstall
  exit 0
fi

# Verify toolchain
if ! command -v make >/dev/null 2>&1; then
  echo "Error: 'make' is required to build ClawMotion." >&2
  exit 1
fi

CC_BIN="${CC:-cc}"
if ! command -v "$CC_BIN" >/dev/null 2>&1; then
  if command -v gcc >/dev/null 2>&1; then
    CC_BIN="gcc"
  elif command -v clang >/dev/null 2>&1; then
    CC_BIN="clang"
  else
    echo "Error: No C compiler found (cc, gcc, or clang)." >&2
    exit 1
  fi
fi

echo "==> Building ClawMotion from $SCRIPT_DIR"
make -C "$SCRIPT_DIR" clean >/dev/null
make -C "$SCRIPT_DIR" CC="$CC_BIN" NO_SDL="$NO_SDL"

echo "==> Installing to $PREFIX/bin/clawmotion"
make -C "$SCRIPT_DIR" PREFIX="$PREFIX" NO_SDL="$NO_SDL" install

BIN_DIR="$PREFIX/bin"
echo ""
echo "ClawMotion installed successfully!"
"$BIN_DIR/clawmotion" version

case ":$PATH:" in
  *":$BIN_DIR:"*) ;;
  *)
    echo ""
    echo "NOTE: $BIN_DIR is not currently in your PATH."
    echo "Add it to your shell profile (~/.bashrc or ~/.zshrc):"
    echo "  export PATH=\"$BIN_DIR:\$PATH\""
    ;;
esac

echo ""
echo "Quick start:"
echo "  clawmotion init my-video   # create a starter project"
echo "  cd my-video && clawmotion . # open current directory in the editor"
echo "  clawmotion examples/demo    # open the bundled demo project"
