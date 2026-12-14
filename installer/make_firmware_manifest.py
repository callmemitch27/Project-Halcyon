"""Write a release's firmware.json and copy its images, for the release assets that online.py reads.

    python make_firmware_manifest.py --tag v1.4.0 [--out DIR]

Built from core.py's bundled tables (RELEASE, IMAGES, OPTIONAL_IMAGES, PAST_GB_CORES, MIN_INSTALLER), with
every image checked first. Attach everything in DIR (default: firmware-release) to the GitHub release.
"""
import argparse, shutil, sys
from pathlib import Path

import core, online


def build(tag):
    def entry(key):
        return (core.IMAGES.get(key) or core.OPTIONAL_IMAGES[key])[0], core.image(key)
    images, optional = {}, {}
    for key in core.IMAGES:
        name, path = entry(key)
        images[key] = (name, core.digest(key), path.stat().st_size)
    for key in core.OPTIONAL_IMAGES:
        if core.bundled(key):
            name, path = entry(key)
            optional[key] = (name, core.digest(key), path.stat().st_size)
        else:
            optional[key] = (None, None, None)
    online.version(tag)
    return online.Manifest(core.RELEASE, tag, core.MIN_INSTALLER, images, optional, dict(core.PAST_GB_CORES))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--tag', required=True, help='the release tag, e.g. v1.4.0')
    ap.add_argument('--out', default='firmware-release', help='the folder to write (default: firmware-release)')
    args = ap.parse_args(argv)
    m = build(args.tag)
    out = Path(args.out)
    if out.exists() and any(out.iterdir()):
        print('%s is not empty: use a new folder, so nothing stale is attached to the release.' % out)
        return 1
    out.mkdir(parents=True, exist_ok=True)
    for key, (name, _sha, _size) in [*m.images.items(), *m.optional.items()]:
        if name is not None:
            shutil.copyfile(core.image(key), out / name)
    (out / 'firmware.json').write_bytes(online.manifest_json(m))
    print('%s: firmware.json and %d images in %s' % (m.release, len(list(out.iterdir())) - 1, out))
    return 0


if __name__ == '__main__':
    sys.exit(main())
