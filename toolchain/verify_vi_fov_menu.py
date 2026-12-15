"""Check the generated menu and runtime before compiling the PS5 payload."""
from pathlib import Path
import re
import struct
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
import prepare_vi_menu as prep


def main():
    path = Path(sys.argv[1])
    header = path.read_text()
    source = path.with_name("vipatch.c").read_text()
    body = header.split("static const struct pline g_names[] = {", 1)[1].split("\n};", 1)[0]
    rows = {int(m[2], 16): bytes.fromhex(m[4]) for m in prep.ROW.finditer(body)}
    symbols = {int(i): int(a, 16) - 16 for i, a in re.findall(
        r"^#define OWNTOG_TITLE_(\d+)\s+0x([0-9a-fA-F]+)u", header, re.MULTILINE)}
    visible = {i for i, a in symbols.items() if struct.unpack_from("<I", rows[a])[0] == prep.TAB_ID}
    assert visible == {0, 1, 2, 3, 7, 8, 9, 10}, visible
    assert [struct.unpack_from("<I", rows[symbols[i]], 36)[0] for i in (1, 0, 2)] == [998, 999, 1000]
    assert rows[symbols[10]][8:16] == rows[symbols[9]][8:16]
    assert struct.unpack_from("<III", rows[symbols[10]], 40) == (30, 400, 5)
    image = b"".join(rows[a] for a in (0x9ECA400, 0x9ECA800, 0x9ECAC00, 0x9ECB000, 0x9ECB400, 0x9ECB800))
    base = 0x400000 + 0x9ECA400
    def localized(key):
        key_bytes = struct.pack("<Q", key)
        location = image[:8 + 72 * 16].index(key_bytes)
        pair = struct.unpack_from("<Q", image, location + 8)[0] - base
        text = struct.unpack_from("<Q", image, pair + 8)[0] - base
        return image[text:image.index(0, text)]
    for i, name in ((9, b"First Person FOV"), (10, b"Third Person FOV")):
        title, description = struct.unpack_from("<II", rows[symbols[i]], 16)
        assert localized(title) == name, (i, localized(title), name)
        assert not localized(description).strip()
    for i in prep.IMAGE_ROWS:
        description = struct.unpack_from("<I", rows[symbols[i]], 20)[0]
        assert not localized(description).strip()
    assert '    tpfov_tick(&t);' in source
    assert '    radvol_tick();' not in source
    assert 'g_rv_last = -1; g_tpfov_last = -1;' in source
    assert 'notify("%s %s", t->name' not in source
    assert 'notify("First person FOV' not in source
    assert 'notify("FOV ' not in source
    assert 'notify("%d patches could not be added' in source  # errors remain visible
    assert '"FOV", 1, 6, gV' in header
    fov = header.split("static const struct pline gV[] = {", 1)[1].split("\n};", 1)[0]
    hooks = {int(m[2], 16): bytes.fromhex(m[4]) for m in prep.ROW.finditer(fov)}
    assert {0xE83D000, 0xE83D200} <= hooks.keys()
    assert 0x8F6A270 not in hooks and 0x8F6BFA8 not in hooks
    detector_call = hooks[0xE83D000][0xB2:0xB7]
    assert detector_call[0] == 0xE8
    assert 0xE83D000 + 0xB7 + struct.unpack_from("<i", detector_call, 1)[0] == 0xE83D200
    # The complete emitted FOV program must be outside Sword's entire padding.
    for address, data in hooks.items():
        assert not (address < 0x8F6C000 and address + len(data) > 0x8F69300)
    for site in (0xA7A35B, 0xA7A44C, 0xA78625, 0x196C03C):
        branch = hooks[site]
        assert branch[0] == 0xE9
        target = site + 5 + struct.unpack_from("<i", branch, 1)[0]
        assert 0xE83D000 <= target < 0xE83D000 + len(hooks[0xE83D000])
    assert 'fov_install_private()' in source
    assert '#define VERSION   "1.9.2-fov-r2"' in source
    print("Menu verified: only six image controls plus two FOV rows; descriptions and change notifications are blank")


if __name__ == "__main__":
    main()
