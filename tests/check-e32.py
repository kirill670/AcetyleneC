import argparse
import binascii
import struct
import zlib
from pathlib import Path


def check(ok, message):
    if not ok:
        raise ValueError(message)


def verify(path, expected_dlls=()):
    data = path.read_bytes()

    def word(at):
        return struct.unpack_from('<I', data, at)[0]

    check(len(data) >= 156 and data[16:20] == b'EPOC', 'missing E32 header')
    check(word(0) in (0x10000079, 0x1000007a), 'unexpected UID1')
    uid_crc = binascii.crc_hqx(data[:12:2], 0) | binascii.crc_hqx(data[1:12:2], 0) << 16
    check(word(12) == uid_crc, 'wrong UID checksum')
    code, size = word(100), word(48)
    h = bytearray(data[:code])
    struct.pack_into('<I', h, 20, 0xc90fdaa2)
    check(word(20) == (zlib.crc32(h, 0xffffffff) ^ 0xffffffff), 'wrong E32 header CRC')
    check(word(28) == 0 and code + size <= len(data) and word(72) < size, 'invalid code segment')
    check(word(56) <= word(60) and word(64) > 0, 'invalid heap or stack')
    dlls = {}
    sites = set()
    imports = word(108)
    if imports:
        end = imports + word(imports)
        check(code + size <= imports < end <= len(data), 'invalid import section')
        pos = imports + 4
        names = []
        for _ in range(word(84)):
            name_at, count = struct.unpack_from('<II', data, pos)
            name_at += imports
            pos += 8
            check(pos + 4 * count <= end and imports < name_at < end and count, 'invalid import block')
            name = data[name_at:data.index(0, name_at, end)].decode('ascii').lower()
            check(name.endswith('.dll') and name not in dlls, 'invalid DLL name')
            ordinals = []
            for _ in range(count):
                site = word(pos)
                pos += 4
                check(site % 4 == 0 and site + 4 <= size and site not in sites, 'bad import site')
                ordinal = word(code + site) & 0xffff
                check(ordinal, 'zero import ordinal')
                sites.add(site)
                ordinals.append(ordinal)
            dlls[name] = ordinals
            names.append(name_at)
        check(pos <= min(names), 'DLL names overlap import blocks')
    check(len(dlls) == word(84), 'DLL count differs')
    for expected in expected_dlls:
        check(any(n.split('{')[0] == expected.lower() or n == expected.lower() for n in dlls),
              f'missing imports from {expected}')
    total = 0
    for table, length in ((word(112), size), (word(116), word(52))):
        if not table:
            continue
        end, count, pos = table + 8 + word(table), word(table + 4), table + 8
        check(end <= len(data), 'relocation section exceeds image')
        found = set()
        while pos < end:
            page, block = struct.unpack_from('<II', data, pos)
            check(page % 4096 == 0 and block >= 8 and block % 4 == 0 and pos + block <= end,
                  'invalid relocation block')
            for (record,) in struct.iter_unpack('<H', data[pos + 8:pos + block]):
                if not record:
                    continue
                at = page + (record & 4095)
                check(record >> 12 in (1, 2, 3) and at % 4 == 0 and at + 4 <= length and at not in found,
                      'invalid base relocation')
                found.add(at)
            pos += block
        check(len(found) == count, 'wrong relocation count')
        total += count
    print(f'{path.name}: UID {word(8):08x}, {len(sites)} imports in {len(dlls)} DLLs, {total} relocations')
    return dlls


if __name__ == '__main__':
    args = argparse.ArgumentParser()
    args.add_argument('image', type=Path)
    args.add_argument('dll', nargs='*')
    ns = args.parse_args()
    verify(ns.image, ns.dll)
