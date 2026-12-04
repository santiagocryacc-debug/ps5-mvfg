"""Build the requested menu variant from the pinned VI-Patch v1.9.2 header."""

import argparse
import hashlib
from pathlib import Path
import re
import struct

UPSTREAM_SOURCE_SHA256 = "ae9d86e282691768e00d5837d311916c1350d8645cec2f56af2d0c585dcbc4da"
UPSTREAM_SHA256 = "865b03ab34f53d7d979a2a4950263db8b3c17ffff6913efdb10613abfb6558e7"
GAME_BASE = 0x400000
TAB_ID = 0xF2C8EDFE
ROW_LIST = 0xE7C72C0
ROW = re.compile(
    r'^([ \t]*\{0x([0-9a-f]+),\s*(\d+),\s*"[0-9a-f]+",\s*")'
    r'([0-9a-f]+)("\},[^\n]*)$',
    re.MULTILINE,
)

# Title and registration records for the seven existing on/off controls.
KEEP = {
    "No Vignette": (0x9ECA1B0, 0xE7C7500, 0x8B8B0024),
    "No Dark Edges": (0x9ECA200, 0xE7C7568, 0xA26156E5),
    "No depth of field": (0x9ECA250, 0xE7C75D0, 0xB07BEF41),
    "No lens flare": (0x9ECA2A0, 0xE7C7638, 0x234B47F2),
    "No Motion Blur": (0x9EC96D0, 0xE7C77D8, 0x875C11E4),
    "No Bloom": (0x9EC9720, 0xE7C7840, 0x067998D2),
    "No Camera Shake": (0x9EC99F0, 0xE7C7020, 0x9AFAEFD2),
}

# Time and Weather are borrowed stock rows, registered separately from ROW_LIST.
# Omitting their overrides leaves the original rows and the stock registration intact.
MANUAL_WORLD_OVERRIDES = {
    0xAB98BE4, 0xAB98BE8, 0xAB98BEC, 0xAB98BF4, 0xAB98BFC, 0xAB98C04,
    0xAB71339, 0xAB71355, 0xAB75826, 0xAB98AF8, 0xAB98AFC, 0xAB98B04,
    0xAB98B0C, 0xAB98B14, 0xAB98B1C,
}
DEFAULT_ON = {"First person", "Unlock hidden settings"}


def patch_menu(header):
    before, body = header.split("static const struct pline g_names[] = {", 1)
    menu, after = body.split("\n};", 1)
    records = {
        int(match[2], 16): bytes.fromhex(match[4]) for match in ROW.finditer(menu)
    }
    if not MANUAL_WORLD_OVERRIDES <= records.keys():
        raise ValueError("Missing upstream Weather/Time menu overrides")

    registrations = {GAME_BASE + registration for _, registration, _ in KEEP.values()}
    original_list = [ptr for (ptr,) in struct.iter_unpack("<Q", records[ROW_LIST])]
    if len(original_list) != 22 or original_list[-1] != 0:
        raise ValueError("Unexpected upstream registration list")
    if not registrations <= set(original_list):
        raise ValueError("Expected menu registrations are missing")

    # The upstream registrar stops at the first null pointer. Preserve its buffer size.
    ordered = [ptr for ptr in original_list if ptr in registrations]
    ordered.extend([0] * (len(original_list) - len(ordered)))
    replacements = {ROW_LIST: struct.pack("<22Q", *ordered)}
    for title_record, _, title_id in KEEP.values():
        original = records[title_record]
        if len(original) != 80:
            raise ValueError("Unexpected row record size")
        tab, page, _, _, title, description = struct.unpack_from("<6I", original)
        if (tab, page, title) != (TAB_ID, TAB_ID, title_id) or not description:
            raise ValueError("Unexpected upstream row title or description")

    # Keep each valid label key and its fixed-length text slot. A null key can
    # make the game drop the row, so blank the localized text itself instead.
    text_addresses = (0x9ECA400, 0x9ECA800, 0x9ECAC00, 0x9ECB000, 0x9ECB400, 0x9ECB800)
    text_bytes = bytearray().join(records[address] for address in text_addresses)
    description_prefixes = (
        b"Removes the dark corners when driving fast or aiming.",
        b"Removes the dark shading at the top, bottom and sides",
        b"Removes the background blur (depth of field).",
        b"Removes the lens flares from the sun and lights.",
        b"Fully removes the motion blur when driving fast or turning the camera.",
        b"Removes the bloom glow around lights, the sun and the sky.",
        b"Removes the camera shake when shooting, from explosions",
    )
    for prefix in description_prefixes:
        if text_bytes.count(prefix) != 1:
            raise ValueError("Expected one localized string for each description")
        start = text_bytes.index(prefix)
        end = text_bytes.index(0, start)
        text_bytes[start:end] = b" " * (end - start)
    for old in (b"VI-Patch\0", b"VI-PATCH\0"):
        if text_bytes.count(old) != 1:
            raise ValueError("Expected one tab title spelling")
        text_bytes = text_bytes.replace(old, b"VI PATCH\0", 1)
    start = 0
    for address in text_addresses:
        end = start + len(records[address])
        replacements[address] = text_bytes[start:end]
        start = end

    def rewrite(match):
        address = int(match[2], 16)
        if address in MANUAL_WORLD_OVERRIDES:
            return ""
        if address in replacements:
            return match[1] + replacements[address].hex() + match[5]
        return match[0]

    menu = ROW.sub(rewrite, menu)
    return before + "static const struct pline g_names[] = {" + menu + "\n};" + after


def patch_defaults(header):
    before, groups = header.split("static const struct pgroup GROUPS[] = {", 1)
    groups, after = groups.split("\n};", 1)
    names = set()

    def set_default(match):
        name = match[2]
        names.add(name)
        return match[1] + str(int(name in DEFAULT_ON))

    groups = re.sub(r'^(\s*\{"([^"]+)",\s*)[01](?=,)', set_default, groups, flags=re.MULTILINE)
    if len(names) != 30 or not DEFAULT_ON <= names:
        raise ValueError("Unexpected VI-Patch configuration keys")
    return before + "static const struct pgroup GROUPS[] = {" + groups + "\n};" + after


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("header", type=Path)
    path = parser.parse_args().header
    original = path.read_bytes()
    if hashlib.sha256(original).hexdigest() != UPSTREAM_SHA256:
        raise SystemExit("Expected the unmodified VI-Patch v1.9.2 patches.h")
    source_path = path.with_name("vipatch.c")
    source = source_path.read_bytes()
    if hashlib.sha256(source).hexdigest() != UPSTREAM_SOURCE_SHA256:
        raise SystemExit("Expected the unmodified VI-Patch v1.9.2 vipatch.c")
    success_popup = b'    else notify("%d patches applied", ok + already);\n'
    ready_popup = b'    if (pid < 0) notify("ready. Start GTA VI now.");\n'
    for popup in (success_popup, ready_popup):
        if source.count(popup) != 1:
            raise SystemExit("Expected one occurrence of each startup notification")
        source = source.replace(popup, b"", 1)

    patched = patch_defaults(patch_menu(original.decode("utf-8")))
    path.write_bytes(patched.encode("utf-8"))
    source_path.write_bytes(source)
    print("VI-Patch menu: " + ", ".join(KEEP))
    print("Defaults enabled: " + ", ".join(sorted(DEFAULT_ON)))


if __name__ == "__main__":
    main()
