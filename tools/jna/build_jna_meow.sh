#!/bin/sh
# Build JNA's native dispatch library (libjnidispatch.so) for OHOS aarch64.
#
# Self-contained in the JNA source tree: it compiles JNA's bundled libffi
# 3.4.4, generates the two JNI headers that upstream normally produces with
# `javac -h`, then compiles native/dispatch.c + native/callback.c.
# The JNA *jar* is NOT built here; it comes from the game's libraries.
#
# Usage:
#   sh build_jna_meow.sh --src DIR --sdk-native DIR --jni-include DIR \
#       --out DIR [--build DIR] [--arch NAME]
#
# Required:
#   --src DIR          JNA source tree (has native/, src/com/sun/jna/, common.xml)
#   --sdk-native DIR   OHOS SDK native dir (llvm/, sysroot/)
#   --jni-include DIR  directory containing jni.h and jni_md.h
#   --out DIR          output dir; receives libjnidispatch.so
# Optional:
#   --build DIR        scratch dir (default <out>/build)
#   --arch NAME        OHOS arch (default arm64-v8a; only arm64-v8a here)
#   -h, --help         show this help
#
# The JNA source tree is never modified.
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"

usage() {
  sed -n '2,23p' "$0" | sed 's/^# \{0,1\}//'
}

die() {
  echo "error: $*" >&2
  exit 1
}

SRC=""
SDK_NATIVE=""
JNI_INCLUDE=""
OUT=""
BUILD=""
ARCH=arm64-v8a

while [ "$#" -gt 0 ]; do
  case "$1" in
    --src)         SRC="$2";         shift 2 ;;
    --sdk-native)  SDK_NATIVE="$2";  shift 2 ;;
    --jni-include) JNI_INCLUDE="$2"; shift 2 ;;
    --out)         OUT="$2";         shift 2 ;;
    --build)       BUILD="$2";       shift 2 ;;
    --arch)        ARCH="$2";        shift 2 ;;
    -h|--help)     usage; exit 0 ;;
    *)             echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

[ -n "$SRC" ]        || die "--src is required"
[ -n "$SDK_NATIVE" ] || die "--sdk-native is required"
[ -n "$JNI_INCLUDE" ] || die "--jni-include is required"
[ -n "$OUT" ]        || die "--out is required"

case "$ARCH" in
  arm64-v8a) TRIPLE="aarch64-linux-ohos"; TGT="AARCH64" ;;
  *) die "unsupported --arch '$ARCH' (only arm64-v8a supported)" ;;
esac

[ -d "$SRC" ] || die "JNA source not found: $SRC"
[ -d "$SDK_NATIVE" ] || die "SDK native dir not found: $SDK_NATIVE"
[ -f "$JNI_INCLUDE/jni.h" ] || die "no jni.h under $JNI_INCLUDE"
mkdir -p "$OUT"
SRC="$(cd "$SRC" && pwd)"
SDK_NATIVE="$(cd "$SDK_NATIVE" && pwd)"
JNI_INCLUDE="$(cd "$JNI_INCLUDE" && pwd)"
OUT="$(cd "$OUT" && pwd)"
[ -n "$BUILD" ] || BUILD="$OUT/build"
mkdir -p "$BUILD"
BUILD="$(cd "$BUILD" && pwd)"
[ "$BUILD" != "/" ] || die "refusing to use / as build dir"

[ -f "$SRC/common.xml" ] || die "not a JNA tree (missing common.xml): $SRC"
[ -f "$SRC/native/dispatch.c" ] || die "missing native/dispatch.c"
[ -f "$SRC/native/callback.c" ] || die "missing native/callback.c"
[ -f "$SRC/src/com/sun/jna/Native.java" ] || die "missing Native.java"
[ -f "$SRC/src/com/sun/jna/Function.java" ] || die "missing Function.java"
FFI_SRC="$SRC/native/libffi"
[ -f "$FFI_SRC/include/ffi.h.in" ] || die "missing JNA-bundled libffi (include/ffi.h.in)"
[ -d "$FFI_SRC/src/aarch64" ] || die "missing JNA-bundled libffi aarch64 backend"
[ -f "$HERE/gen_headers.py" ] || die "missing $HERE/gen_headers.py"
[ -f "$HERE/fficonfig.h" ] || die "missing $HERE/fficonfig.h"
command -v python3 >/dev/null 2>&1 || die "python3 is required"

if [ -x "$SDK_NATIVE/llvm/bin/${TRIPLE}-clang" ]; then
  CC="$SDK_NATIVE/llvm/bin/${TRIPLE}-clang"
  TARGET_FLAGS=""
else
  CC="$SDK_NATIVE/llvm/bin/clang"
  TARGET_FLAGS="--target=$TRIPLE --sysroot=$SDK_NATIVE/sysroot"
fi
AR="$SDK_NATIVE/llvm/bin/llvm-ar"
STRIP="$SDK_NATIVE/llvm/bin/llvm-strip"
NM="$SDK_NATIVE/llvm/bin/llvm-nm"
READELF="$SDK_NATIVE/llvm/bin/llvm-readelf"
[ -x "$CC" ] || die "compiler not found: $CC"
[ -x "$AR" ] || die "llvm-ar not found: $AR"
[ -x "$STRIP" ] || die "llvm-strip not found: $STRIP"
[ -x "$NM" ] || die "llvm-nm not found: $NM"
[ -x "$READELF" ] || die "llvm-readelf not found: $READELF"

# ---- JNA native ABI version / API checksum (from JNA's common.xml) -----------
jni_field() {
  sed -n "s/.*name=\"$1\" value=\"\([^\"]*\)\".*/\1/p" "$SRC/common.xml" | head -1
}
JNI_MAJOR="$(jni_field jni.major)"
JNI_MINOR="$(jni_field jni.minor)"
JNI_REVISION="$(jni_field jni.revision)"
JNI_MD5="$(jni_field jni.md5)"
[ -n "$JNI_MAJOR" ] && [ -n "$JNI_MINOR" ] && [ -n "$JNI_REVISION" ] && [ -n "$JNI_MD5" ] \
  || die "could not read jni.major/minor/revision/md5 from $SRC/common.xml"
JNI_VERSION="${JNI_MAJOR}.${JNI_MINOR}.${JNI_REVISION}"
echo "JNA native ABI: $JNI_VERSION (checksum $JNI_MD5)"

# ---- clean work dir, generate JNA headers -----------------------------------
rm -rf "$BUILD"
mkdir -p "$BUILD/gen" "$BUILD/ffi/include" "$BUILD/ffi/obj" "$BUILD/jna"
python3 "$HERE/gen_headers.py" \
  "$SRC/src/com/sun/jna/Native.java" \
  "$SRC/src/com/sun/jna/Function.java" \
  "$BUILD/gen"

# ---- build JNA's bundled libffi --------------------------------------------
FFI_VERSION="$(sed -n 's/^AC_INIT(\[libffi\],\[\([0-9][0-9.]*\)\].*/\1/p' "$FFI_SRC/configure.ac" | head -1)"
[ -n "$FFI_VERSION" ] || FFI_VERSION="3.4.4"
sed -e "s/@VERSION@/$FFI_VERSION/g" \
    -e "s/@TARGET@/$TGT/g" \
    -e "s/@HAVE_LONG_DOUBLE@/1/g" \
    -e "s/@FFI_EXEC_TRAMPOLINE_TABLE@/0/g" \
    "$FFI_SRC/include/ffi.h.in" > "$BUILD/ffi/include/ffi.h"
if grep -q '@[A-Z_]*@' "$BUILD/ffi/include/ffi.h"; then
  die "unresolved @placeholder@ in generated ffi.h"
fi
cp "$HERE/fficonfig.h" "$BUILD/ffi/include/fficonfig.h"

echo "libffi: $FFI_VERSION"
FFI_CF="-D__MUSL__ -O2 -fPIC -std=gnu11"
for f in prep_cif types raw_api java_raw_api closures tramp; do
  "$CC" $TARGET_FLAGS $FFI_CF \
    -I"$BUILD/ffi/include" -I"$FFI_SRC/include" -I"$FFI_SRC/src" -I"$FFI_SRC/src/aarch64" \
    -c "$FFI_SRC/src/$f.c" -o "$BUILD/ffi/obj/$f.o"
done
"$CC" $TARGET_FLAGS $FFI_CF -DHAVE_LONG_DOUBLE_VARIANT=0 \
  -I"$BUILD/ffi/include" -I"$FFI_SRC/include" -I"$FFI_SRC/src" -I"$FFI_SRC/src/aarch64" \
  -c "$FFI_SRC/src/aarch64/ffi.c" -o "$BUILD/ffi/obj/ffi.o"
"$CC" $TARGET_FLAGS $FFI_CF \
  -I"$BUILD/ffi/include" -I"$FFI_SRC/include" -I"$FFI_SRC/src" -I"$FFI_SRC/src/aarch64" \
  -c "$FFI_SRC/src/aarch64/sysv.S" -o "$BUILD/ffi/obj/sysv.o"
"$AR" rcs "$BUILD/ffi/libffi.a" "$BUILD"/ffi/obj/*.o

missing=""
for s in ffi_prep_cif ffi_call ffi_prep_closure_loc ffi_closure_alloc ffi_closure_free; do
  "$NM" -g "$BUILD/ffi/libffi.a" 2>/dev/null | grep -qE " T $s$" || missing="$missing $s"
done
[ -z "$missing" ] || die "JNA libffi missing entry points:$missing"

# ---- compile + link JNA ----------------------------------------------------
# The macro values are string literals; the quotes are part of the argument.
JNA_CF="-O2 -fPIC -fno-omit-frame-pointer -fno-strict-aliasing -D_REENTRANT"
for src in dispatch callback; do
  "$CC" $TARGET_FLAGS $JNA_CF \
    -DNO_JAWT -DFFI_STATIC_BUILD \
    -DJNA_JNI_VERSION="\"$JNI_VERSION\"" -DCHECKSUM="\"$JNI_MD5\"" \
    -W -Wall -Wno-unused -Wno-parentheses \
    -I"$BUILD/gen" -I"$JNI_INCLUDE" -I"$BUILD/ffi/include" \
    -I"$FFI_SRC/include" -I"$FFI_SRC/src" -I"$FFI_SRC/src/aarch64" -I"$SRC/native" \
    -c "$SRC/native/$src.c" -o "$BUILD/jna/$src.o"
done
"$CC" $TARGET_FLAGS -shared \
  -o "$OUT/libjnidispatch.so" \
  "$BUILD/jna/dispatch.o" "$BUILD/jna/callback.o" "$BUILD/ffi/libffi.a" \
  -Wl,-soname,libjnidispatch.so -Wl,-Bsymbolic
"$STRIP" --strip-unneeded "$OUT/libjnidispatch.so"

# ---- verify ---------------------------------------------------------------
DYN="$("$READELF" -d "$OUT/libjnidispatch.so")"
NEEDED="$(printf '%s\n' "$DYN" | sed -n 's/.*Shared library: \[\(.*\)\].*/\1/p')"
[ -n "$NEEDED" ] || die "libjnidispatch.so has no DT_NEEDED"
for dep in $NEEDED; do
  [ "$dep" = "libc.so" ] || die "unexpected DT_NEEDED '$dep' in libjnidispatch.so"
done
printf '%s\n' "$DYN" | grep -F 'Library soname: [libjnidispatch.so]' >/dev/null \
  || die "SONAME is not libjnidispatch.so"

# Capture once: piping llvm-nm directly into grep -q closes the pipe early and
# makes llvm-nm print "error: write on a pipe with no reader".
SYMS="$("$NM" -D --defined-only "$OUT/libjnidispatch.so" 2>/dev/null)"
for s in Java_com_sun_jna_Native_getNativeVersion \
         Java_com_sun_jna_Native_getAPIChecksum \
         Java_com_sun_jna_Native_getLastError \
         Java_com_sun_jna_Native_invokeVoid \
         Java_com_sun_jna_Native_createNativeCallback \
         JNI_OnLoad; do
  printf '%s\n' "$SYMS" | grep -E " $s\$" >/dev/null || die "missing export: $s"
done
njava="$(printf '%s\n' "$SYMS" | grep -c 'Java_com_sun_jna_' || true)"
[ "$njava" -ge 60 ] || die "only $njava Java_com_sun_jna_* exports (expected the full JNA set)"
echo "  DT_NEEDED: libc.so; SONAME: libjnidispatch.so; $njava Java_com_sun_jna_* exports"
echo "OK -> $OUT/libjnidispatch.so ($(wc -c < "$OUT/libjnidispatch.so") bytes, libffi $FFI_VERSION, native ABI $JNI_VERSION)"
sha256sum "$OUT/libjnidispatch.so"
