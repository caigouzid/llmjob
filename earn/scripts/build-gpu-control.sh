#!/usr/bin/env bash
# Build the small NVML control addon and stage it where electron-builder packs
# every native addon. It has no CUDA dependency, so unlike pearl_core it builds
# in the normal installer workflow on the same runner.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT/native/control"
node "$ROOT/node_modules/node-gyp/bin/node-gyp.js" rebuild
mkdir -p "$ROOT/vendor/native"
cp build/Release/gpu_control.node "$ROOT/vendor/native/mvss-gpu-control.node"
ls -l "$ROOT/vendor/native/mvss-gpu-control.node"
