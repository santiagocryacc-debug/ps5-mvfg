"""Build the requested menu variant from the pinned VI-Patch v1.9.2 header."""

import argparse
import hashlib
from pathlib import Path
import re
import struct
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from relocate_vi_fov import relocate_fov

UPSTREAM_SOURCE_SHA256 = "ae9d86e282691768e00d5837d311916c1350d8645cec2f56af2d0c585dcbc4da"
UPSTREAM_SHA256 = "865b03ab34f53d7d979a2a4950263db8b3c17ffff6913efdb10613abfb6558e7"
ROW = re.compile(
    r'^([ \t]*\{0x([0-9a-f]+),\s*(\d+),\s*"[0-9a-f]+",\s*")'
    r'([0-9a-f]+)("\},[^\n]*)$',
    re.MULTILINE,
)

TAB_ID = 0xF2C8EDFE
HIDDEN_TAB_ID = 0x56504844
IMAGE_ROWS = {0, 1, 2, 3, 7, 8}
FOV_ROWS = {9, 10}

# Restore the original stock definitions for the borrowed Time and Weather
# controls. Keep the upstream initialization and registration hooks.
WORLD_ROW_OVERRIDES = {
    0xAB98BE4, 0xAB98BE8, 0xAB98BEC, 0xAB98BF4, 0xAB98BFC, 0xAB98C04,
    0xAB71339, 0xAB71355, 0xAB75826, 0xAB98AF8, 0xAB98AFC, 0xAB98B04,
    0xAB98B0C, 0xAB98B14, 0xAB98B1C,
}
DEFAULT_ON = {"First person", "Unlock hidden settings", "FOV"}


def patch_menu(header):
    before, body = header.split("static const struct pline g_names[] = {", 1)
    menu, after = body.split("\n};", 1)
    records = {
        int(match[2], 16): bytes.fromhex(match[4]) for match in ROW.finditer(menu)
    }
    replacements = {}
    row_symbols = {
        int(index): int(title_address, 16) - 16
        for index, title_address in re.findall(
            r"^#define OWNTOG_TITLE_(\d+)\s+0x([0-9a-fA-F]+)u", header, re.MULTILINE
        )
    }
    if set(row_symbols) != set(range(21)) or not WORLD_ROW_OVERRIDES <= records.keys():
        raise ValueError("Unexpected upstream menu layout")

    # Keep the complete upstream registration and descriptor layout. A row
    # assigned to an unregistered tab stays addressable but is not displayed.
    visible_tag = struct.pack("<II", TAB_ID, TAB_ID)
    hidden_tag = struct.pack("<II", HIDDEN_TAB_ID, HIDDEN_TAB_ID)
    if any(hidden_tag in data for data in records.values()):
        raise ValueError("Hidden tab ID already exists in the upstream menu")
    for index, address in row_symbols.items():
        data = records[address]
        if len(data) != 80 or not data.startswith(visible_tag):
            raise ValueError(f"Unexpected upstream descriptor for row {index}")
        if index not in IMAGE_ROWS | FOV_ROWS:
            replacements[address] = hidden_tag + data[8:]
        # Preserve the ordering of the ELF installed on the console.
        if index in {0, 1, 2}:
            data = bytearray(replacements.get(address, data))
            struct.pack_into("<I", data, 36, {0: 999, 1: 998, 2: 1000}[index])
            replacements[address] = bytes(data)

    # The unused Radio Volume row already has its own stable uint storage.
    # Reuse it for third-person FOV, without the old unsaved stock Camera field.
    address = row_symbols[10]
    data = bytearray(records[address])
    data[8:16] = records[row_symbols[9]][8:16]  # Camera section
    struct.pack_into("<III", data, 40, 30, 400, 5)  # show percent directly
    replacements[address] = bytes(data)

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
        b"0 = Off: only the game setting (Camera > First Person > Field of View).",
    )
    for prefix in description_prefixes:
        if text_bytes.count(prefix) != 1:
            raise ValueError("Expected one localized string for each description")
        start = text_bytes.index(prefix)
        end = text_bytes.index(0, start)
        text_bytes[start:end] = b" " * (end - start)
    text_bytes = text_bytes.replace(b"No Depth of Field\0", b"No Depth Of Field\0", 1)

    # Redirect the two existing localized entries, keeping their valid keys.
    # Store the longer title in the old radio description and use the old title
    # slot for a blank description. No other string offsets change.
    title_at = text_bytes.index(b"Radio Volume\0")
    desc_at = text_bytes.index(b"Volume of the VI-Patch radio music only")
    desc_end = text_bytes.index(0, desc_at)
    text_bytes[title_at:title_at + len(b"Radio Volume")] = b" " * len(b"Radio Volume")
    text_bytes[desc_at:desc_end] = b" " * (desc_end - desc_at)
    title = b"Third Person FOV\0"
    text_bytes[desc_at:desc_at + len(title)] = title
    runtime_base = 0x400000 + text_addresses[0]
    old_title = struct.pack("<Q", runtime_base + title_at)
    old_desc = struct.pack("<Q", runtime_base + desc_at)
    table_end = 2 * 1024
    table = bytes(text_bytes[:table_end])
    if table.count(old_title) != 1 or table.count(old_desc) != 1:
        raise ValueError("Expected unique Radio Volume localized pointers")
    title_pointer = table.index(old_title)
    desc_pointer = table.index(old_desc)
    text_bytes[title_pointer:title_pointer + 8] = old_desc
    text_bytes[desc_pointer:desc_pointer + 8] = old_title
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
        if address in WORLD_ROW_OVERRIDES:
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

    # Preserve the installed ELF's quiet image toggles and silence both FOV
    # controls too. Keep failure notifications and all diagnostic log messages.
    quiet_lines = (
        b'            if (!r) notify("%s %s (next start)", t->name, v ? "on" : "off");\n',
        b'            notify("%s %s", t->name, want ? "on" : "off");\n',
        b'            if (g_own_last != 0xffffffffu) notify("FOV %u%%", pct);\n',
        b'    if (v) notify("First person FOV %u%%", 30 + 5 * v); else notify("First person FOV off (game setting)");\n',
        b'        if (!first && tch) notify("FOV %d%%", t);   /* fov.txt edit while playing (the FP row notifies itself) */\n',
    )
    for line in quiet_lines:
        if source.count(line) != 1:
            raise SystemExit("Unexpected notification source layout")
        source = source.replace(line, b"", 1)
    source = source.replace(b'    int first = !g_mem_t, tch = t != g_mem_t;\n', b'', 1)
    runtime = Path(__file__).with_name("vi_fov_runtime.inc").read_bytes()
    anchor = b'static long file_size(const char *p)'
    if source.count(anchor) != 1:
        raise SystemExit("Unexpected third-person FOV insertion point")
    source = source.replace(anchor, runtime + b'\n' + anchor, 1)
    source = source.replace(
        b'    radvol_tick();                           /* VI-PATCH > Experimental > Radio Volume row -> player "vol N" */\n',
        b'', 1,
    )
    source = source.replace(b'    fov_read(&t, &p);\n', b'    fov_read(&t, &p);\n    tpfov_tick(&t);\n', 1)
    source = source.replace(b'g_rv_last = -1;   /* new game:', b'g_rv_last = -1; g_tpfov_last = -1;   /* new game:', 1)
    source = source.replace(b'static void radvol_tick(void)', b'__attribute__((unused)) static void radvol_tick(void)', 1)

    installer = Path(__file__).with_name("vi_fov_install.inc").read_bytes()
    anchor = b'static void own_tick(void) {'
    if source.count(anchor) != 1:
        raise SystemExit("Unexpected private-memory initialization point")
    source = source.replace(anchor, installer + b'\n' + anchor, 1)
    anchor = b'        if (!g_on[i] || !in_own(g)) continue;\n'
    if source.count(anchor) != 1:
        raise SystemExit("Unexpected deferred patch loop")
    source = source.replace(anchor, anchor + b'''        if (g->l == gV) {
            if (fov_install_private()) bad++; else ok++;
            continue;
        }
''', 1)
    source = source.replace(b'#define FOV_HOOK 0x8F6A2C1u', b'#define FOV_HOOK 0xE83D051u', 1)
    source = source.replace(b'#define VERSION   "1.9.2"', b'#define VERSION   "1.9.2-fov-r2"', 1)

    patched = patch_defaults(patch_menu(original.decode("utf-8")))
    patched = relocate_fov(patched, path.parent / "asm")
    path.write_bytes(patched.encode("utf-8"))
    source_path.write_bytes(source)
    print("VI PATCH menu: six image controls and two FOV controls; blank descriptions, quiet changes")
    print("Defaults enabled: " + ", ".join(sorted(DEFAULT_ON)))


if __name__ == "__main__":
    main()
