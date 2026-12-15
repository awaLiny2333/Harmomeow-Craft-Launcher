#!/bin/sh
# Meowcraft wrapper around the standalone build_jna_meow.sh.
#
# Pins JNA 5.15.0 (whose native ABI is 7.0.2) and builds its bundled libffi
# 3.4.4 for OHOS.  The JNA jar is not produced here: it is supplied by the
# game's libraries (MC 26.4 uses jna-5.19.1-mojang.jar and loads JNA during
# NativeLibrariesBootstrap.loadJNA()).
#
# Source checkouts live in the workspace-level ref/ (never inside the app repo);
# build trees, logs and artifacts go to stuffs/research/jna/.
#
# Usage:
#   sh tools/jna/rebuild_for_meowcraft.sh
#
# Override the OHOS SDK native dir with $OHOS_SDK_NATIVE if it is not at the
# default Homebrew location.
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
PROJ="$(cd "$HERE/../.." && pwd)"      # Meowcraft project dir
WS="$(cd "$PROJ/.." && pwd)"           # workspace: holds ref/ and stuffs/

REF="$WS/ref"
RES="$WS/stuffs/research/jna"
OUT="$RES/out"
LOG="$RES/build-meow.log"
SDK="${OHOS_SDK_NATIVE:-$HOME/.harmonybrew/opt/ohos-sdk/native}"
JNI_INCLUDE="$PROJ/libs/meowcraftlib/src/main/cpp/meowcraftbridge"

JNA_TAG="5.15.0"
JNA_COMMIT="fad4d1dc4e791f8083d6a3afa28a3ea8bdcbe0ee"

GIT="git -c http.sslVerify=false"

ensure_repo() {
  dir="$1"; url="$2"; rev="$3"; want_commit="$4"; name="$5"
  if [ ! -d "$dir/.git" ]; then
    echo "=== clone $name @ $rev ==="
    $GIT clone --depth 1 --branch "$rev" "$url" "$dir"
    have="$(git -C "$dir" rev-parse HEAD 2>/dev/null || echo unknown)"
    [ "$have" = "$want_commit" ] || \
      echo "warning: cloned $name at $have, expected $want_commit" >&2
  else
    have="$(git -C "$dir" rev-parse HEAD 2>/dev/null || echo unknown)"
    if [ "$have" != "$want_commit" ]; then
      echo "warning: $dir is at $have, expected $want_commit (not changing the checkout)" >&2
    fi
  fi
}

mkdir -p "$REF" "$RES" "$OUT"

ensure_repo "$REF/jna" "https://github.com/java-native-access/jna.git" "$JNA_TAG" "$JNA_COMMIT" JNA

set +e
sh "$HERE/build_jna_meow.sh" \
  --src "$REF/jna" \
  --sdk-native "$SDK" \
  --jni-include "$JNI_INCLUDE" \
  --out "$OUT" \
  --build "$RES/build-ohos" >"$LOG" 2>&1
RC=$?
set -e

cat "$LOG"
[ "$RC" -eq 0 ] || exit "$RC"

echo "log: $LOG"
