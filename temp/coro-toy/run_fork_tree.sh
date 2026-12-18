#!/usr/bin/env bash
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
EMSDK=${EMSDK:-/workspace/emsdk}
LLVM_BIN=${LLVM_BIN:-/workspace/llvm23-release/bin}
OPT=${OPT:-$LLVM_BIN/opt}
LLVM_LINK=${LLVM_LINK:-$LLVM_BIN/llvm-link}
PLUGIN=${PLUGIN:-$HERE/../../tools/fork-pass/forkable_coroutinize.so}
WASM_LD=${WASM_LD:-$EMSDK/upstream/bin/wasm-ld}
BUILD=${BUILD:-$HERE/build-fork-tree}

rm -rf "$BUILD"
mkdir -p "$BUILD"

source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1

emcc -emit-llvm -c "$HERE/fork_tree.c" -o "$BUILD/program.bc"
emcc -emit-llvm -c "$HERE/../../tools/fork-pass/kernel.c" -o "$BUILD/kernel.bc"
"$LLVM_LINK" "$BUILD/program.bc" "$BUILD/kernel.bc" -o "$BUILD/merged.bc"

"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize \
  "$BUILD/merged.bc" -o "$BUILD/transformed.bc"
"$LLVM_BIN/llvm-dis" "$BUILD/transformed.bc" -o "$BUILD/transformed.ll"

if grep -q 'call.*@microkernel_fork(' "$BUILD/transformed.ll"; then
  echo "FAIL a fork call survived the transform"
  exit 1
fi

# The tree walk is real only if no resume function resumes another frame.
# Every child frame is resumed by the kernel or by the driver helper.
python3 - "$BUILD/transformed.ll" <<'PY'
import re
import sys

text = open(sys.argv[1]).read()
offenders = []
for body in re.split(r"\ndefine ", text):
    if not body.startswith(("ptr", "void", "i32")):
        continue
    name = re.search(r"@([A-Za-z0-9_.]+)\(", body)
    if name is None or not name.group(1).endswith(".resume"):
        continue
    if re.search(r"call void @llvm\.coro\.resume", body):
        offenders.append(name.group(1))
if offenders:
    print("FAIL resume functions drive child frames: " + " ".join(offenders))
    sys.exit(1)
print("PASS no resume function drives another frame")
PY

"$WASM_LD" --no-entry --export-all "$BUILD/transformed.bc" -o "$BUILD/fork-tree.wasm"
node "$HERE/check_fork_tree.mjs" "$BUILD/fork-tree.wasm"
