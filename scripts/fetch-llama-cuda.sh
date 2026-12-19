#!/usr/bin/env bash
#
# Download the official llama.cpp CUDA build (Linux x64) into
# ~/.local/share/japanosint/llama-cuda/.
#
# native/llama/llama-server is a CPU-only build. launch.sh prefers the CUDA
# build whenever it is installed and an NVIDIA GPU answers nvidia-smi, so
# running this once is what puts the models on the GPU.
#
# Nothing is compiled and no root is needed: the release ships the server, its
# shared libraries, and (the second archive) the CUDA runtime it links against.
# Under WSL the GPU driver itself comes from Windows (/usr/lib/wsl/lib).
#
#   scripts/fetch-llama-cuda.sh            # the pinned build below
#   LLAMA_CPP_TAG=b13000 scripts/fetch-llama-cuda.sh
#
# The tag is pinned on purpose — llama.cpp publishes a build per commit, and a
# launcher that picks up whatever is newest changes behaviour between two runs.
# b12907 is the build this stack was tested with (2026-12-01).
set -euo pipefail

TAG="${LLAMA_CPP_TAG:-b12907}"
CUDA="${LLAMA_CPP_CUDA:-12.8}"
# Installed OUTSIDE the repo, in the user's data directory: it is 1.1 GB of
# shared libraries wired together with symlinks, and the repo usually sits on a
# Windows drive under WSL — where symlinks are unreliable and every library
# load goes through the slow /mnt/c bridge. launch.sh looks in the same place.
DEST="${LLAMA_CUDA_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/japanosint/llama-cuda}"
CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/jo-llama-$TAG"
BASE="https://github.com/ggml-org/llama.cpp/releases/download/$TAG"

mkdir -p "$CACHE"
for f in "llama-$TAG-bin-ubuntu-cuda-$CUDA-x64.tar.gz" \
         "cudart-llama-$TAG-bin-ubuntu-cuda-$CUDA-x64.tar.gz"; do
  if [ ! -f "$CACHE/$f.ok" ]; then
    echo "[fetch-llama-cuda] downloading $f"
    curl -fL --retry 3 -C - -o "$CACHE/$f" "$BASE/$f"
    touch "$CACHE/$f.ok"
  fi
done

# The two archives unpack into DIFFERENT directories: llama-<tag>/ (the server
# and its libraries, with libfoo.so -> libfoo.so.N symlinks) and
# cudart-llama-<tag>-…/ (libcudart, libcublas, libcublasLt). The server's
# directory becomes DEST and the runtime libraries are moved in beside it —
# without them libggml-cuda.so does not load and the server silently lists no
# devices and runs on the CPU.
X="$CACHE/x"; rm -rf "$X"; mkdir -p "$X"
for f in "$CACHE"/*.tar.gz; do tar -xzf "$f" -C "$X"; done
SRV="$(find "$X" -type f -name llama-server | head -1)"
[ -n "$SRV" ] || { echo "[fetch-llama-cuda] no llama-server in the archives" >&2; exit 1; }
rm -rf "$DEST"; mkdir -p "$(dirname "$DEST")"
mv "$(dirname "$SRV")" "$DEST"
find "$X" \( -type f -o -type l \) -name '*.so*' -exec mv {} "$DEST/" \;
chmod +x "$DEST/llama-server"
rm -rf "$X"

echo "[fetch-llama-cuda] installed $TAG to $DEST ($(du -sh "$DEST" | cut -f1))"
DEVS="$(LD_LIBRARY_PATH="$DEST:${LD_LIBRARY_PATH:-}" "$DEST/llama-server" --list-devices 2>&1 | tail -4)"
echo "$DEVS"
# A build that lists no device would be picked by launch.sh and run on the CPU
# while looking like the GPU build. Say so and fail.
if echo "$DEVS" | grep -q '(none)'; then
  echo "[fetch-llama-cuda] the CUDA backend did not load — missing libraries:" >&2
  LD_LIBRARY_PATH="$DEST" ldd "$DEST/libggml-cuda.so" 2>&1 | grep 'not found' >&2 || true
  exit 1
fi
