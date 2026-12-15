#!/usr/bin/env python3
"""Generate JNA's two native headers without javac -h.

JNA's native code includes `com_sun_jna_Native.h` and
`com_sun_jna_Function.h`, which upstream normally produces with `javac -h`.
The C code only consumes the generated `static final` constants, so this
script extracts exactly those from the Java sources.  It is the fallback the
original JNA PoC used (and it produces byte-identical headers for JNA 5.15.0).

Usage: gen_headers.py <Native.java> <Function.java> <out-dir>
"""

import os
import re
import sys


def emit(src: str, cls: str, outdir: str) -> int:
    with open(src, encoding="utf-8") as f:
        text = f.read()
    pattern = re.compile(
        r"static\s+final\s+(int|long|boolean)\s+([A-Z_][A-Z0-9_]*)\s*=\s*([^;]+);"
    )
    defines = []
    for match in pattern.finditer(text):
        typ, name, value = match.group(1), match.group(2), match.group(3).strip()
        if typ == "boolean":
            value = "1L" if value == "true" else "0L"
        else:
            value = value.rstrip("lL")
            if not value.endswith("L"):
                value += "L"
        defines.append("#define %s_%s %s" % (cls, name, value))

    lines = [
        "#include <jni.h>",
        "#ifndef _Included_%s" % cls,
        "#define _Included_%s" % cls,
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
    ]
    lines.extend(defines)
    lines.extend([
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "#endif",
    ])
    out = os.path.join(outdir, cls + ".h")
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote %s (%d defines)" % (out, len(defines)))
    return len(defines)


def main() -> int:
    if len(sys.argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    native_java, function_java, outdir = sys.argv[1:]
    os.makedirs(outdir, exist_ok=True)
    for path in (native_java, function_java):
        if not os.path.isfile(path):
            print("error: Java source not found: " + path, file=sys.stderr)
            return 1
    emit(native_java, "com_sun_jna_Native", outdir)
    emit(function_java, "com_sun_jna_Function", outdir)
    return 0


if __name__ == "__main__":
    sys.exit(main())
