#!/usr/bin/env bash
# Install the pinned ps5-payload-dev SDK used by BD-Mute v2.
set -euo pipefail

SDK_COMMIT="ca939c8d983adfce23df9d58d803695452424e3b"
SDK_REPO="https://github.com/ps5-payload-dev/sdk.git"
DESTDIR="${DESTDIR:-/opt/ps5-payload-sdk}"
WORKDIR="${WORKDIR:-/tmp/ps5-payload-sdk-src}"

need() {
  command -v "$1" >/dev/null 2>&1 || {
    echo "missing required tool: $1" >&2
    exit 1
  }
}

need git
need make
need clang-18
need llvm-config-18
need xxd

rm -rf "$WORKDIR"
git clone --filter=blob:none "$SDK_REPO" "$WORKDIR"
git -C "$WORKDIR" checkout --detach "$SDK_COMMIT"
make -C "$WORKDIR" DESTDIR="$DESTDIR" clean install

echo "Installed ps5-payload-sdk $SDK_COMMIT to $DESTDIR"
echo "Export: export PS5_PAYLOAD_SDK=$DESTDIR"
