#!/bin/sh
# Meowcraft wrapper around build_oshi_common_meow.sh (OSHI 7.x / FFM split).
#
# The 26.4 Fabric instance under stuffs/test-fabric supplies the 7.7.2 libraries
# (oshi-common, slf4j, jspecify). The OSHI source comes from ref/oshi.
#
# Usage:
#   sh tools/oshi/rebuild_common_for_meowcraft.sh 7.7.2
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
PROJ="$(cd "$HERE/../.." && pwd)"      # Meowcraft project dir
WS="$(cd "$PROJ/.." && pwd)"           # workspace: holds ref/ and stuffs/

exec sh "$HERE/build_oshi_common_meow.sh" \
  --oshi-repo "$WS/ref/oshi" \
  --minecraft "$WS/stuffs/test-fabric" \
  --cache "$WS/ref/jna-cache" \
  --out "$PROJ/entry/src/main/resources/rawfile/oshi-overrides" \
  "$@"
