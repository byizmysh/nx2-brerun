"""Pack the UI masks after the shared legacy atlas has been verified.

All record layouts and the four fixed table offsets stay intact. The HUD can
still read ASCII directly, even before the heap or the UI is initialized.
"""
from pathlib import Path
import re
import struct
import sys
import zlib

PAGE = 16384
RECORD = struct.Struct("<IIbbBBB3x")


def tables(header):
    def field(key):
        return int(re.search(r"\bFONT_" + key + r" = (\d+)", header)[1])

    def gallery(key):
        return list(map(int, re.search(r"BR_GALLERY_" + key + r" \{([0-9,]+)\}", header)[1].split(",")))

    if field("RECORD") != RECORD.size or "BR_FONT_PAGES" in header:
        raise ValueError("Unexpected input atlas")
    fixed = [(0 if face == "SMALL" else field(face + "_OFFSET"), field(face + "_COUNT"))
             for face in ("SMALL", "BIG", "FOOTER", "DETAIL")]
    offsets, counts = gallery("OFFSETS"), gallery("COUNTS")
    if not offsets or len(offsets) != len(counts):
        raise ValueError("Invalid gallery tables")
    return fixed + list(zip(offsets, counts))


def pack(header, original):
    layout = tables(header)
    payload = bytearray(sum(n for _, n in layout) * RECORD.size)
    page = bytearray()
    blocks, gallery = [], []
    target = 0
    for i, (start, count) in enumerate(layout):
        if i < 4 and start != target:
            raise ValueError("Changed fixed table offset")
        if i >= 4:
            gallery.append(target)
        for j in range(count):
            code, source, x, y, w, h, advance = RECORD.unpack_from(original, start + j * RECORD.size)
            size = (w * h + 1) // 2
            mask = original[source:source + size]
            if len(mask) != size or size > PAGE:
                raise ValueError("Invalid glyph dimensions or offset")
            if code < 128 or not size:
                at = len(payload)
                payload.extend(mask)
            else:
                if len(page) + size > PAGE:
                    blocks.append(zlib.compress(page))
                    page.clear()
                at = 0x80000000 | len(blocks) << 16 | len(page)
                page.extend(mask)
            RECORD.pack_into(payload, target, code, at, x, y, w, h, advance)
            target += RECORD.size
    if page:
        blocks.append(zlib.compress(page))
    if not blocks or len(blocks) >= 32768 or len(payload) >= 0x80000000:
        raise ValueError("Unsupported font size")
    offsets = [len(payload)]
    for block in blocks:
        payload.extend(block)
        offsets.append(len(payload))
    header = re.sub(r"BR_GALLERY_OFFSETS \{[0-9,]+\}", "BR_GALLERY_OFFSETS {" +
                    ",".join(map(str, gallery)) + "}", header)
    header += f"\n#define BR_FONT_PAGE_SIZE {PAGE}\n#define BR_FONT_PAGES {len(blocks)}\n"
    header += "#define BR_FONT_OFFSETS {" + ",".join(map(str, offsets)) + "}\n"
    header += "const unsigned char *br_font_pixels(const unsigned char *entry);\n"
    return header, payload


if __name__ == "__main__":
    h, atlas = map(Path, sys.argv[1:])
    text, data = pack(h.read_text(), atlas.read_bytes())
    print(f"UI atlas: {atlas.stat().st_size} -> {len(data)} bytes")
    h.write_text(text)
    atlas.write_bytes(data)
