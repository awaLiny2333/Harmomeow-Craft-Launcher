#!/bin/sh
# Build Meowcraft-patched oshi-common jars (the OSHI 7.x / FFM-era layout).
#
# OSHI 7.x split the old single oshi-core jar into oshi-common (shared Linux /
# common JDK 8 classes) and native providers (oshi-core-ffm, JDK 25).  The OHOS
# CPU patch still lives in LinuxCentralProcessor.java, which is now
# oshi-common/src/main/java/oshi/hardware/common/platform/linux/LinuxCentralProcessor.java.
# Rebuilding just that class and overlaying it on the upstream oshi-common jar
# keeps the upstream manifest, module-info, services and untouched classes.
#
# Usage:
#   sh build_oshi_common_meow.sh --oshi-repo DIR --minecraft DIR --cache DIR --out DIR \
#       <oshi-version> [<oshi-version> ...]
#
# Required:
#   --oshi-repo DIR   full oshi git clone (must have the `oshi-parent-<v>` tag)
#   --minecraft DIR   game dir; its `libraries/` is used read-only as the first
#                     source for oshi-common / slf4j / jspecify jars
#   --cache DIR       writable dir for missing dependency jars (Maven Central)
#   --out DIR         output dir; receives oshi-common-<v>-meow.jar and updates
#                     manifest.txt in place (other entries are preserved)
#
# Optional:
#   --patcher FILE    patch script (default: patch_oshi.py next to this script)
#   -h, --help        show this help
#
# Requires: JDK 9+ for `javac --release 8`, python3, curl, git.
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"

usage() {
  sed -n '2,27p' "$0" | sed 's/^# \{0,1\}//'
}

OSHI_REPO=""
MC_DIR=""
CACHE=""
OUT=""
PATCHER="$HERE/patch_oshi.py"
VERSIONS=""

while [ "$#" -gt 0 ]; do
  case "$1" in
    --oshi-repo) OSHI_REPO="$2"; shift 2 ;;
    --minecraft) MC_DIR="$2"; shift 2 ;;
    --cache)     CACHE="$2"; shift 2 ;;
    --out)       OUT="$2"; shift 2 ;;
    --patcher)   PATCHER="$2"; shift 2 ;;
    -h|--help)   usage; exit 0 ;;
    --)          shift; break ;;
    -*)          echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
    *)           VERSIONS="$VERSIONS $1"; shift ;;
  esac
done
while [ "$#" -gt 0 ]; do VERSIONS="$VERSIONS $1"; shift; done

[ -n "$OSHI_REPO" ] || { echo "error: --oshi-repo is required" >&2; usage >&2; exit 2; }
[ -n "$MC_DIR" ]    || { echo "error: --minecraft is required" >&2; usage >&2; exit 2; }
[ -n "$CACHE" ]     || { echo "error: --cache is required" >&2; usage >&2; exit 2; }
[ -n "$OUT" ]       || { echo "error: --out is required" >&2; usage >&2; exit 2; }
[ -n "$VERSIONS" ]  || { echo "error: at least one <oshi-version> is required" >&2; usage >&2; exit 2; }
[ -f "$PATCHER" ]   || { echo "error: patcher not found: $PATCHER" >&2; exit 2; }
[ -d "$OSHI_REPO/.git" ] || [ -f "$OSHI_REPO/.git" ] || {
  echo "error: --oshi-repo is not a git clone: $OSHI_REPO" >&2; exit 2; }
command -v javac >/dev/null 2>&1 || { echo "error: javac not found" >&2; exit 2; }

LIB="$MC_DIR/libraries"
mkdir -p "$CACHE" "$OUT"
MANIFEST="$OUT/manifest.txt"

# resolve_jar <group-path> <artifact> <version> -> absolute jar path
resolve_jar() {
  RJ_GROUP="$1"; RJ_ART="$2"; RJ_VER="$3"
  RJ_NAME="$RJ_ART-$RJ_VER.jar"
  if [ -f "$LIB/$RJ_GROUP/$RJ_ART/$RJ_VER/$RJ_NAME" ]; then
    echo "$LIB/$RJ_GROUP/$RJ_ART/$RJ_VER/$RJ_NAME"; return
  fi
  if [ -f "$CACHE/$RJ_NAME" ]; then echo "$CACHE/$RJ_NAME"; return; fi
  echo "  downloading $RJ_NAME ..." >&2
  curl -sL --max-time 90 --retry 3 --retry-delay 2 -o "$CACHE/$RJ_NAME" \
    "https://repo1.maven.org/maven2/$RJ_GROUP/$RJ_ART/$RJ_VER/$RJ_NAME" \
    || { echo "download failed: $RJ_NAME" >&2; exit 1; }
  echo "$CACHE/$RJ_NAME"
}

# pom_prop <tag> <file> <prop> -> value
pom_prop() {
  git -C "$OSHI_REPO" show "$1:$2" 2>/dev/null \
    | grep -oE "<$3>[^<]+" | head -1 | sed 's/.*>//'
}

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

for V in $VERSIONS; do
  TAG="oshi-parent-$V"
  SRC_REL="oshi-common/src/main/java/oshi/hardware/common/platform/linux/LinuxCentralProcessor.java"
  if ! git -C "$OSHI_REPO" cat-file -e "$TAG^{commit}" 2>/dev/null; then
    echo "error: oshi tag not found: $TAG (run: git -C $OSHI_REPO fetch --tags)" >&2
    exit 1
  fi
  if ! git -C "$OSHI_REPO" cat-file -e "$TAG:$SRC_REL" 2>/dev/null; then
    echo "error: $TAG has no $SRC_REL (not an OSHI 7.x FFM layout?)" >&2
    exit 1
  fi

  JSPEC_VER=$(pom_prop "$TAG" "pom.xml" jspecify.version)
  [ -z "$JSPEC_VER" ] && { echo "cannot determine jspecify.version for $V" >&2; exit 1; }
  SLF4J_VER=$(pom_prop "$TAG" "pom.xml" slf4j.version)
  [ -z "$SLF4J_VER" ] && { echo "cannot determine slf4j.version for $V" >&2; exit 1; }

  BASE=$(resolve_jar com/github/oshi oshi-common "$V")
  SLF4J=$(resolve_jar org/slf4j slf4j-api "$SLF4J_VER")
  JSPEC=$(resolve_jar org/jspecify jspecify "$JSPEC_VER")

  V_TMP="$TMP/$V"
  rm -rf "$V_TMP"
  SRC="$V_TMP/$SRC_REL"
  mkdir -p "$(dirname "$SRC")"
  git -C "$OSHI_REPO" show "$TAG:$SRC_REL" > "$SRC"
  python3 "$PATCHER" "$SRC"

  CLASSES="$V_TMP/classes"
  mkdir -p "$CLASSES"
  echo "=== oshi-common $V ($TAG) slf4j=$SLF4J_VER jspecify=$JSPEC_VER ==="
  javac -encoding UTF-8 --release 8 -nowarn -proc:none -implicit:none \
    -cp "$BASE:$SLF4J:$JSPEC" -d "$CLASSES" "$SRC"

  JAR="$OUT/oshi-common-$V-meow.jar"
  python3 "$HERE/pack_overlay_jar.py" "$BASE" "$CLASSES" "$JAR"

  # Verify the overlay actually contains the patched class (catches a silent
  # compile/overlay mismatch before it gets into an HAP).
  python3 - "$JAR" <<'PY'
import sys, zipfile
p = sys.argv[1]
b = zipfile.ZipFile(p).read('oshi/hardware/common/platform/linux/LinuxCentralProcessor.class')
if b'meow.cpu.chip' not in b:
    raise SystemExit('ERROR: patched LinuxCentralProcessor.class lacks meow.cpu.chip')
PY

  # Preserve all other lines (e.g. old oshi-core and legacy 1.1 entries).
  python3 - "$MANIFEST" "oshi-common-$V.jar=oshi-common-$V-meow.jar" <<'PY'
import sys
path, line = sys.argv[1], sys.argv[2]
key = line.split('=', 1)[0]
lines = []
try:
    with open(path, encoding='utf-8') as f:
        lines = [l.rstrip('\n') for l in f]
except FileNotFoundError:
    pass
lines = [l for l in lines if not l.startswith(key + '=')]
lines.append(line)
with open(path, 'w', encoding='utf-8') as f:
    f.write('\n'.join(lines) + '\n')
PY

  echo "OK -> $JAR ($(wc -c < "$JAR") bytes)"
done

echo "== manifest =="
cat "$MANIFEST"
