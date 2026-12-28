from pathlib import Path
import struct
import subprocess
import sys

from PIL import Image, ImageDraw, ImageFont

def charset(path):
    encoded = subprocess.check_output(
        ["fc-query", "-i", "0", "-f", "%{charset}", str(path)], text=True
    ).split()
    ranges = [tuple(int(part, 16) for part in value.split("-")) for value in encoded]
    return {point for bounds in ranges for point in range(bounds[0], bounds[-1] + 1)}


def glyph(font, point):
    character = chr(point)
    left, top, right, bottom = font.getbbox(character, anchor="ls")
    width, height = right - left, bottom - top
    mask = Image.new("L", (width, height))
    if width and height:
        ImageDraw.Draw(mask).text((-left, -top), character, font=font, fill=255, anchor="ls")
    return left, top, width, height, round(font.getlength(character)), mask.tobytes()


main_path, asian_path, regular_path, header, atlas = map(Path, sys.argv[1:])
main_chars, asian_chars, regular_chars = map(charset, (main_path, asian_path, regular_path))
latin_cyrillic = (
    set(range(32, 0x0250))
    | set(range(0x0300, 0x0530))
    | set(range(0x1E00, 0x1F00))
    | set(range(0x2000, 0x2070))
    | {0x20AC, 0x2122, 0x2191, 0x2193, 0x2212, 0x25A1, 0xFFFD}
)
cjk = (
    set(range(0x3000, 0x3130))
    | set(range(0x31F0, 0x3200))
    | set(range(0x3400, 0xA000))
    | set(range(0xAC00, 0xD7A4))
    | set(range(0xFF00, 0xFFF0))
)
tables, image = [], bytearray()
for size, points, face, characters in (
    (25, latin_cyrillic | cjk, main_path, main_chars),
    (46, latin_cyrillic, main_path, main_chars),
    (25, latin_cyrillic, regular_path, regular_chars),
    (22, latin_cyrillic, regular_path, regular_chars),
):
    fonts = [ImageFont.truetype(str(font), size, layout_engine=ImageFont.Layout.BASIC) for font in (face, asian_path)]
    table = []
    for point in sorted(points):
        if point in characters:
            font = fonts[0]
        elif point in asian_chars:
            font = fonts[1]
        else:
            continue
        left, top, width, height, advance, mask = glyph(font, point)
        table.append((point, len(image), left, top, width, height, advance))
        # Four bits per pixel are enough for antialiasing at the console's scale.
        opacity = [(value + 8) // 17 for value in mask]
        if len(opacity) & 1:
            opacity.append(0)
        image.extend(low | high << 4 for low, high in zip(opacity[::2], opacity[1::2]))
    tables.append(table)
# Check international glyph coverage for user-supplied game and profile names.
assert {0x041F, 0x043E, 0x043A, 0x0435, 0x043C, 0x043D, *map(ord, " — Café 新しい冒険.")} <= {entry[0] for entry in tables[0]}
assert {0x0412, 0x044B, 0x0431, 0x0440, 0x0430, 0x0442, 0x044C, 0x0401, 0x0436, 0x0438, 0x043A, *map(ord, " · Café — …")} <= {entry[0] for entry in tables[2]}
assert set(map(ord, "Slot 1 · Checking progress…")) <= {entry[0] for entry in tables[3]}
record = struct.Struct("<IIbbBBB3x")
data_at = sum(len(table) * record.size for table in tables)
with atlas.open("wb") as output:
    for table in tables:
        for point, offset, left, top, width, height, advance in table:
            output.write(record.pack(point, data_at + offset, left, top, width, height, advance))
    output.write(image)
header.write_text(
    f"enum {{ FONT_SMALL_COUNT = {len(tables[0])}, FONT_BIG_COUNT = {len(tables[1])}, "
    f"FONT_FOOTER_COUNT = {len(tables[2])}, FONT_DETAIL_COUNT = {len(tables[3])}, FONT_RECORD = {record.size}, "
    f"FONT_BIG_OFFSET = {len(tables[0]) * record.size}, "
    f"FONT_FOOTER_OFFSET = {(len(tables[0]) + len(tables[1])) * record.size}, "
    f"FONT_DETAIL_OFFSET = {sum(len(table) for table in tables[:3]) * record.size} }};\n"
    "extern const unsigned char iz_font[];\n",
    encoding="ascii",
)

# Keep the original tables byte-identical for Classic and the in-game HUD.
# Gallery uses a heavier, tighter face. Rasterize at 3x and filter once at
# build time, retaining the same packed mask format and draw cost.
with atlas.open("ab") as output, header.open("a", encoding="ascii") as defines:
    offsets, counts = [], []
    for size, weight in [(27, "Bold"), (46, "ExtraBold"), (26, "SemiBold"), (22, "Bold"), (68, "ExtraBold"), (31, "SemiBold")]:
        face = main_path.with_name("NotoSans-SemiCondensed" + weight + ".ttf")
        if not face.exists() or main_path.name != "NotoSans-Bold.ttf":
            face = main_path
        supported = sorted(latin_cyrillic & charset(face))
        font = ImageFont.truetype(str(face), size * 3, layout_engine=ImageFont.Layout.BASIC)
        offsets.append(output.tell())
        counts.append(len(supported))
        data_at = output.tell() + len(supported) * record.size
        image = bytearray()
        for point in supported:
            ch = chr(point)
            l, t, r, b = font.getbbox(ch, anchor="ls")
            x, y = l // 3, t // 3
            w, h = (r + 2) // 3 - x, (b + 2) // 3 - y
            output.write(record.pack(point, data_at + len(image), x, y, w, h, round(font.getlength(ch) / 3)))
            if not w or not h:
                continue
            mask = Image.new("L", (w * 3, h * 3))
            ImageDraw.Draw(mask).text((-x * 3, -y * 3), ch, font=font, fill=255, anchor="ls")
            alpha = mask.resize((w, h), Image.Resampling.LANCZOS).tobytes()
            image.extend((a+8)//17 | ((b+8)//17 << 4) for a, b in zip(alpha[::2], alpha[1::2]+b'\0'))
        output.write(image)
    defines.write("#define BR_READING_FONT 6\n#define BR_FOCUS_FONT 5\n#define BR_GALLERY_FONTS 1\n")
    defines.write("#define BR_GALLERY_OFFSETS {" + ",".join(map(str, offsets)) + "}\n")
    defines.write("#define BR_GALLERY_COUNTS {" + ",".join(map(str, counts)) + "}\n")
