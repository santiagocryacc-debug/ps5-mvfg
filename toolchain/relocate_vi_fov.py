"""Move VI-Patch's FOV machine code out of Sword's launch-code padding."""
from pathlib import Path
import os
import math
import re
import struct
import subprocess
import tempfile

OLD_CAVE = 0x8F6A270
OLD_DETECTOR = 0x8F6BFA8
NEW_CAVE = 0xE83D000
NEW_DETECTOR = 0xE83D200
RECORD = re.compile(r'(\{0x)([0-9a-f]+)(,\s*)(\d+)(,\s*")([0-9a-f]+)(",\s*")([0-9a-f]+)("\})')


def relocate_fov(header, asm_dir):
    before, body = header.split("static const struct pline gV[] = {", 1)
    body, after = body.split("\n};", 1)
    records = {int(m[2], 16): bytes.fromhex(m[8]) for m in RECORD.finditer(body)}
    if set(records) != {OLD_CAVE, OLD_DETECTOR, 0xA7A35B, 0xA7A44C, 0xA78625, 0x196C03C}:
        raise ValueError("Unexpected FOV hook layout")
    nasm = os.environ.get("NASM", "nasm")
    main_asm = (asm_dir / "fov.asm").read_text()
    detector_asm = (asm_dir / "fov_fp.asm").read_text()
    def bits(value):
        return struct.unpack("<I", struct.pack("<f", value))[0]
    constants = {
        "ASP_LO": bits((16 / 9) * 0.98),
        "ASP_RANGE": bits((16 / 9) * 1.02) - bits((16 / 9) * 0.98),
        "FOV_MAX": bits(160), "PI_360": bits(math.pi / 360),
        "STEP": bits(0.01), "R360_PI": bits(360 / math.pi),
    }
    main_asm = "".join(f"%define {key} 0x{value:x}\n" for key, value in constants.items()) + main_asm
    old_define = "%define ISFP         0x8F6BFA8"
    if main_asm.count(old_define) != 1:
        raise ValueError("Unexpected FOV detector definition")
    with tempfile.TemporaryDirectory(prefix="fov-asm-", dir=asm_dir.parent) as temp:
        temp = Path(temp)
        def assemble(text, define, address):
            src, out = temp / "input.asm", temp / "output.bin"
            src.write_text(text)
            subprocess.run([nasm, "-f", "bin", f"-D{define}=0x{address:x}", "-o", str(out), str(src)], check=True)
            return out.read_bytes()
        # Verify the checked-in assembly reproduces both original blobs before
        # moving any instruction or changing a camera jump.
        if assemble(main_asm, "CAVE", OLD_CAVE) != records[OLD_CAVE]:
            raise ValueError("FOV assembly does not reproduce the pinned header")
        if assemble(detector_asm, "ORG_", OLD_DETECTOR) != records[OLD_DETECTOR]:
            raise ValueError("Detector assembly does not reproduce the pinned header")
        relocated_main = main_asm.replace(old_define, f"%define ISFP         0x{NEW_DETECTOR:X}", 1)
        main = assemble(relocated_main, "CAVE", NEW_CAVE)
        detector = assemble(detector_asm, "ORG_", NEW_DETECTOR)
    if len(main) > NEW_DETECTOR - NEW_CAVE or NEW_DETECTOR + len(detector) > 0xE83F000:
        raise ValueError("FOV code overlaps another allocation or the executable-memory test")
    for match in RECORD.finditer(header):
        address, length = int(match[2], 16), int(match[4])
        if any(address < end and start < address + length for start, end in (
            (NEW_CAVE, NEW_CAVE + len(main)), (NEW_DETECTOR, NEW_DETECTOR + len(detector)))):
            raise ValueError("FOV destination is already used by an upstream patch")

    def rewrite(match):
        address = int(match[2], 16)
        original = match[6]
        if address == OLD_CAVE:
            address, data = NEW_CAVE, main
            original = "00" * len(data)
        elif address == OLD_DETECTOR:
            address, data = NEW_DETECTOR, detector
            original = "00" * len(data)
        else:
            old = bytes.fromhex(match[8])
            if old[0] != 0xE9:
                raise ValueError("Expected a relative camera jump")
            target = address + 5 + struct.unpack_from("<i", old, 1)[0]
            if not OLD_CAVE <= target < OLD_CAVE + len(records[OLD_CAVE]):
                raise ValueError("Camera jump does not target the original FOV code")
            target = NEW_CAVE + target - OLD_CAVE
            data = b"\xe9" + struct.pack("<i", target - address - 5) + old[5:]
        return f'{match[1]}{address:x}{match[3]}{len(data)}{match[5]}{original}{match[7]}{data.hex()}{match[9]}'
    result = before + "static const struct pline gV[] = {" + RECORD.sub(rewrite, body) + "\n};" + after
    print(f"FOV isolated: own memory 0x{NEW_CAVE:x}/0x{NEW_DETECTOR:x}, no launch-padding code")
    return result
