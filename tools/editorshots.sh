#!/usr/bin/env bash
# Capture the editor's menu and Free Memory pages from the emulator.
#
#   make shots                  # build/shots/*.png
#   OUT=docs/images make shots  # refresh the pictures used by the docs
#   SECS=60 make shots          # slower machine / flaky startup
#   ORICUTRON_DIR=... make shots
#
# Boots the no-autoload editor tape, puts build/test.dat in memory with
# PAWS_RAMLOAD and types the menu choices with PAWS_KEYPRESS (the same route
# documented in docs/port.md).  The emulator runs with SDL's dummy video
# driver; its own PAWS_SHOT hook writes the framebuffer as a PPM, which is
# converted to PNG below (no ImageMagick or PIL needed).
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
EMU_DIR=${ORICUTRON_DIR:-$ROOT/reference/upstream_oricutron}
EMU=${ORICUTRON:-$EMU_DIR/oricutron}
OUT=${OUT:-$ROOT/build/shots}
SECS=${SECS:-40}
# The emulator runs from its own directory, so a relative OUT would put the
# frames there instead of here.
case "$OUT" in
    /*) ;;
    *) OUT=$ROOT/$OUT ;;
esac

if [ ! -x "$EMU" ]; then
    echo "no Oricutron binary at $EMU" >&2
    echo "build reference/upstream_oricutron first, or set ORICUTRON" >&2
    exit 1
fi

make -C "$ROOT" editor-test >/dev/null
mkdir -p "$OUT"
TAPE=$ROOT/build/paws-editor-noauto.tap
DB=$ROOT/build/test.dat

# shoot <name> <key-start-frame> <shot-frame> <keys>
shoot()
{
    name=$1
    start=$2
    shot=$3
    keys=$4
    (
        cd "$EMU_DIR"
        SDL_VIDEODRIVER=dummy PAWS_TURBO=1 \
        PAWS_RAMLOAD=200:4700:"$DB" \
        PAWS_KEYPRESS="$start:$keys" \
        PAWS_SHOT="$shot" PAWS_SHOTFILE="$OUT/$name.ppm" \
        "$EMU" --machine atmos -R soft --statusbar none "$TAPE" \
            >/dev/null 2>&1 &
        pid=$!
        sleep "$SECS"
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    )
    if [ ! -s "$OUT/$name.ppm" ]; then
        echo "capture '$name' produced no frame (try SECS=60)" >&2
        return 1
    fi
}

shoot editor-menu-status 400 800 'X|'
shoot free-memory 400 900 'E|F|'
shoot free-memory-after-insert 500 1400 'X|L|I|NEW||E|E|F|'

python3 - "$OUT" <<'PY'
import os
import struct
import sys
import zlib

out = sys.argv[1]


def png(src, dst):
    data = open(src, 'rb').read()
    if not data.startswith(b'P6'):
        raise SystemExit('%s is not a P6 PPM' % src)
    # P6 <width> <height> <max>\n<rgb bytes>
    parts = data.split(b'\n', 3)
    w, h = [int(x) for x in parts[1].split()]
    pixels = parts[3][:w * h * 3]
    rows = b''.join(b'\x00' + pixels[y * w * 3:(y + 1) * w * 3]
                    for y in range(h))

    def chunk(tag, payload):
        body = tag + payload
        return (struct.pack('>I', len(payload)) + body +
                struct.pack('>I', zlib.crc32(body) & 0xFFFFFFFF))

    header = struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)
    open(dst, 'wb').write(
        b'\x89PNG\r\n\x1a\n' +
        chunk(b'IHDR', header) +
        chunk(b'IDAT', zlib.compress(rows, 9)) +
        chunk(b'IEND', b''))


for name in ('editor-menu-status', 'free-memory', 'free-memory-after-insert'):
    src = os.path.join(out, name + '.ppm')
    png(src, os.path.join(out, name + '.png'))
    os.remove(src)
    print(os.path.join(out, name + '.png'))
PY
