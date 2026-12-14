#!/usr/bin/env python3
"""Assemble the reviewed shader headers, preserving the exact verified ELF baseline."""
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
M3 = ROOT / 'native/m3b3'
BASE_SHA = '49491f7b2b59c18e615c3a94127e9c7969945d3242666ab207b9ac08ffafc7b3'
HEADER_SHA = {'mvfg': 'e84feb68e0c61bd06375045144a4f4037c94d2a6e3b4008d21d0d4482cbfad1b',
              'fsr3': '72133d81cbd4ccb163bd638979a81eabca17778578e4c7870d31c4de25d7a84b'}
FSR_SOURCES = 'of_luma of_downsample of_scd of_scd_finalize of_search of_filter of_scale of_warp fi_of_clear fi_of_scatter fi_of_resolve fi_mv_prep fi_mv_scatter_keys fi_mv_scatter_write fi_mv_down4 fi_resolve'.split()

def sha(b):
    return hashlib.sha256(b).hexdigest()

def arrays(text, family):
    result = {}
    for m in re.finditer(r'static const uint32_t g_' + family + r'_spv(\d+)\[\] = \{([\s\S]*?)\};', text):
        words = [int(x, 16) for x in re.findall(r'0x([a-fA-F0-9]+)', m[2])]
        result[int(m[1])] = struct.pack('<%dI' % len(words), *words)
    return result

def replace_array(text, family, p, data):
    words = struct.unpack('<%dI' % (len(data) // 4), data)
    lines = ['  ' + ', '.join(f'0x{x:08x}' for x in words[i:i+8]) + ',' for i in range(0, len(words), 8)]
    replacement = f'static const uint32_t g_{family}_spv{p}[] = {{\n' + '\n'.join(lines) + '\n};'
    return re.sub(r'static const uint32_t g_' + family + rf'_spv{p}\[\] = \{{[\s\S]*?\}};', lambda _: replacement, text)

def validate(data, name):
    tmp = ROOT / 'work/shadowhold-spv'
    tmp.mkdir(parents=True, exist_ok=True)
    file = tmp / (name + '.spv')
    file.write_bytes(data)
    subprocess.run(['spirv-val', '--target-env', 'vulkan1.1', str(file)], check=True)

def prepare(baseline):
    elf = baseline.read_bytes()
    assert sha(elf) == BASE_SHA, 'Wrong baseline ELF'
    metadata = json.loads((HERE / 'baseline-modules.json').read_text())
    for family in ('mvfg', 'fsr3'):
        file = M3 / (family + '_spv.h')
        text = file.read_text().replace('\r', '')
        original = arrays(text, family)
        data = dict(original)
        if family == 'fsr3':
            for record in metadata['fsr3_extraction']:
                p = record['pass']
                binary = elf[record['offset']:record['offset'] + record['bytes']]
                assert sha(binary) == record['sha256']
                data[p] = binary
        else:
            for p, binary in original.items():
                assert binary in elf, f'Baseline MOTION {p} mismatch'
        changed = (6,) if family == 'mvfg' else (15, 16)
        for p in changed:
            name = f'{"motion" if family == "mvfg" else "fsr3"}-{p}.spv'
            data[p] = (HERE / 'spirv' / name).read_bytes()
        for p, binary in data.items():
            validate(binary, f'{family}-{p}')
            text = replace_array(text, family, p, binary)
            if family == 'fsr3':
                text = re.sub(r'(/\* pass ' + str(p) + r': [^\n]*\()\d+( words\) \*/)',
                              lambda m: m[1] + str(len(binary)//4) + m[2], text)
        sizes = ', '.join(str(len(data[p]) // 4) for p in range(len(data)))
        text = re.sub(r'(g_' + family + r'_spv_words\[\d+\] = \{)[^}]+', lambda m: m[1] + sizes, text)
        sources = [M3 / 'mvfg.comp'] if family == 'mvfg' else [M3 / 'fsr3' / (n + '.comp') for n in FSR_SOURCES]
        source_hash = sha(b''.join(p.read_bytes().replace(b'\r', b'') for p in sources))[:16]
        label = 'MVFG' if family == 'mvfg' else 'FSR3'
        text = re.sub(r'(#define ' + label + r'_SRC_HASH ")[a-f0-9]+', lambda m: m[1] + source_hash, text)
        encoded = text.encode()
        assert sha(encoded) == HEADER_SHA[family], f'Reviewed header mismatch: {family}: {sha(encoded)}'
        file.write_bytes(encoded)
        print(f'{family}: exact reviewed header {sha(encoded)}')

def check_elf(baseline, compiled):
    old, new = baseline.read_bytes(), compiled.read_bytes()
    assert sha(old) == BASE_SHA
    records = []
    for family in ('mvfg', 'fsr3'):
        for p, binary in arrays((M3 / (family + '_spv.h')).read_text(), family).items():
            changed = (family == 'mvfg' and p == 6) or (family == 'fsr3' and p >= 15)
            assert new.count(binary) == 1, f'Final ELF missing/duplicate {family} {p}'
            assert (binary not in old) == changed, f'Unexpected baseline change {family} {p}'
            records.append(dict(family=family, pass_index=p, changed=changed, bytes=len(binary), sha256=sha(binary), offset=new.index(binary)))
    record = dict(base_commit='75c255c57c646c571abce4733da66d6f19fa8c1b', baseline_elf_sha256=sha(old), compiled_elf_sha256=sha(new), modules=records, unchanged_modules=28, changed_modules=3, console_test=False)
    (compiled.parent / 'elf-validation.json').write_text(json.dumps(record, indent=2) + '\n')
    print(f'Final ELF {sha(new)}: 3 replaced and 28 baseline modules preserved')

if __name__ == '__main__':
    if sys.argv[1] == 'prepare':
        prepare(Path(sys.argv[2]))
    elif sys.argv[1] == 'check-elf':
        check_elf(Path(sys.argv[2]), Path(sys.argv[3]))
    else:
        raise SystemExit('Expected prepare or check-elf')
