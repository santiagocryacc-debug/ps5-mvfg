#!/bin/bash
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
M3="$REPO/native/m3b3"
VARIANT_NAME="${1:?control or ui required}"
case "$VARIANT_NAME" in control|ui) ;; *) exit 1 ;; esac
ELF_NAME="Sword-v0.9-MOTION-${VARIANT_NAME}.elf"
(
  . "$REPO/toolchain/env.sh"
  export G6_MULTIGEN=1 G6_INLINE=1 G6_MVFG=1
  # Use the reviewed arrays. The base build-all.sh regenerates them; this build deliberately preserves them.
  bash "$M3/check_spv_headers.sh"
  bash "$M3/setup.sh" > /dev/null
  bash "$M3/build-lsfg.sh" > "$REPO/toolchain/module-build.log" 2>&1 || { tail -80 "$REPO/toolchain/module-build.log"; exit 1; }
  cp /tmp/g6mod/lsfg/mod-native.elf "$M3/vk.bin"
  (cd "$M3" && "$LLD" -m elf_x86_64 -r -b binary -o vk_blob.o vk.bin)
)
VARIANT=120 TESTER=1 bash "$REPO/native/one/build.sh"
export PS5_PAYLOAD_SDK="$REPO/toolchain/ps5-payload-sdk"
export LLVM_BIN=/usr/lib/llvm-23/bin
export PAYLOAD="$REPO/native/one/ps5-fg-tester.elf"
OUT="$ELF_NAME" bash "$REPO/native/auto/build.sh"
python3 - "$PAYLOAD" "$REPO/native/auto/$ELF_NAME" <<'PY'
from pathlib import Path
import sys
tester, launcher = [Path(p).read_bytes() for p in sys.argv[1:]]
assert tester.startswith(b'\x7fELF') and launcher.startswith(b'\x7fELF')
assert launcher.count(tester) == 1
PY
