#!/usr/bin/env python3
"""Overlay compiled class files onto an upstream jar, deterministically.

Usage:  pack_overlay_jar.py <base.jar> <classes-dir> <out.jar>

OSHI 7.x split the old single `oshi-core` jar into `oshi-common` (JDK 8
classes) and platform providers (`oshi-core-ffm`, JDK 25). The OHOS CPU patch
only needs to replace oshi-common's LinuxCentralProcessor class. Rebuilding
only that class and overlaying it keeps the upstream manifest, module-info,
service files, and every untouched class byte-for-byte.

All files from <base.jar> are copied (entry name, bytes); every file in
<class-dir> replaces or adds the corresponding entry. A fixed timestamp and
sorted order make the output reproducible. Plain `jar` stamps META-INF with the
current time, which would break that.

This script deliberately does NOT strip a `Multi-Release` manifest line: it
doesn't create a classes directory from scratch, it preserves the base jar's
actual entry layout. Upstream oshi-common 7.7.2 is not multi-release.
"""
import os
import sys
import zipfile

FIXED = (2020, 1, 1, 0, 0, 0)


def main():
    if len(sys.argv) != 4:
        raise SystemExit('usage: pack_overlay_jar.py <base.jar> <classes-dir> <out.jar>')
    base, classes, out = sys.argv[1], sys.argv[2], sys.argv[3]

    with zipfile.ZipFile(base) as z:
        infos = [i for i in z.infolist() if not i.is_dir()]
        entries = {i.filename: z.read(i.filename) for i in infos}

    # Signed jars must be re-signed after changing any entry; refuse silently
    # producing a half-signed jar whose signatures no longer verify.
    sigs = [n for n in entries
            if n.startswith('META-INF/') and n.upper().endswith(('.SF', '.RSA', '.DSA', '.EC'))]
    if sigs:
        raise SystemExit('ERROR: base jar is signed (%s); overlay would invalidate it' % ', '.join(sigs))

    replaced = 0
    for root, _dirs, files in os.walk(classes):
        for name in files:
            path = os.path.join(root, name)
            arc = os.path.relpath(path, classes).replace(os.sep, '/')
            with open(path, 'rb') as f:
                data = f.read()
            if arc in entries and entries[arc] != data:
                replaced += 1
            entries[arc] = data

    if 'META-INF/MANIFEST.MF' not in entries:
        raise SystemExit('ERROR: base jar has no META-INF/MANIFEST.MF')

    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        # MANIFEST.MF first, then all other entries sorted.
        order = ['META-INF/MANIFEST.MF'] + sorted(n for n in entries if n != 'META-INF/MANIFEST.MF')
        for arc in order:
            zi = zipfile.ZipInfo(arc, FIXED)
            zi.compress_type = zipfile.ZIP_DEFLATED
            zi.external_attr = 0o644 << 16
            z.writestr(zi, entries[arc])

    overlay = []
    for root, _dirs, files in os.walk(classes):
        for name in files:
            overlay.append(os.path.relpath(os.path.join(root, name), classes).replace(os.sep, '/'))
    print('packed %s (%d entries; %d overlay files; %d changed)' %
          (out, len(entries), len(overlay), replaced))


if __name__ == '__main__':
    main()
