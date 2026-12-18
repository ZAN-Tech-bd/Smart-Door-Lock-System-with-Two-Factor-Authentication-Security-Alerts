#!/usr/bin/env bash
set -euo pipefail

# Build OTA-ready .bin for GitHub Releases using 2MB x 2 OTA partitions (no_fs)
ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
SKETCH_DIR="$ROOT_DIR/SmartDoorLock"
OUT_DIR="$ROOT_DIR/firmware"
FQBN="esp32:esp32:esp32:PartitionScheme=no_fs"

mkdir -p "$OUT_DIR"
echo "Compiling SmartDoorLock with FQBN: $FQBN ..."
arduino-cli compile --fqbn "$FQBN" --output-dir "$OUT_DIR/build" "$SKETCH_DIR"

cp "$OUT_DIR/build/SmartDoorLock.ino.bin" "$OUT_DIR/SmartDoorLock.bin"
echo ""
echo "Ready for GitHub Release:"
echo "  Binary:   $OUT_DIR/SmartDoorLock.bin"
echo "  Manifest: $OUT_DIR/version.json"
echo ""
echo "Next steps to publish a Cloud OTA release:"
echo "  1. Bump FW_VERSION in SmartDoorLock/SmartDoorLock.ino and firmware/version.json"
echo "  2. Run ./scripts/build_release.sh"
echo "  3. Create GitHub Release tag (e.g. v1.2.0) and attach firmware/SmartDoorLock.bin"
echo "  4. Push updated firmware/version.json to main"
