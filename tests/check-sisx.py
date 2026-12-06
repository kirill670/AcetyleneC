import argparse
import binascii
import hashlib
import re
import struct
import subprocess
import tempfile
import zlib
from pathlib import Path


def check(condition, message):
    if not condition:
        raise ValueError(message)


def word(data, at=0):
    return struct.unpack_from('<I', data, at)[0]


def fields(data):
    pos = 0
    while pos < len(data):
        kind, length = struct.unpack_from('<II', data, pos)
        end = pos + 8 + length
        padded = (end + 3) & ~3
        check(padded <= len(data) and not any(data[end:padded]), 'invalid SIS field size or padding')
        yield kind, data[pos + 8:end], pos, data[pos:padded]
        pos = padded


def one(data, kind):
    items = list(fields(data))
    check(len(items) == 1 and items[0][0] == kind, f'expected SIS field {kind}')
    return items[0][1]


def array(data, kind):
    data = one(data, 2)
    check(word(data) == kind, f'expected array of {kind}')
    pos = 4
    while pos < len(data):
        length = word(data, pos)
        end = pos + 4 + length
        padded = (end + 3) & ~3
        check(padded <= len(data) and not any(data[end:padded]), 'bad SIS array element')
        yield data[pos + 4:end]
        pos = padded


def unpack(data):
    method, size = struct.unpack_from('<IQ', data)
    check(method in (0, 1), 'unsupported compression')
    raw = zlib.decompress(data[12:]) if method else data[12:]
    check(len(raw) == size, 'uncompressed size differs')
    return raw


def verify_signature(body, signed):
    signatures, certs = list(fields(body))
    check(signatures[0] == 2 and certs[0] == 22, 'incomplete certificate chain')
    cert = one(certs[1], 37)
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        public = subprocess.run(['openssl', 'x509', '-inform', 'DER', '-pubkey', '-noout'],
                                input=cert, capture_output=True, check=True).stdout
        (root / 'public.pem').write_bytes(public)
        count = 0
        for item in array(signatures[3], 36):
            algorithm, signature = list(fields(item))
            oid = one(algorithm[1], 1).decode('utf-16le')
            check(algorithm[0] == 38 and signature[0] == 37 and
                  oid in ('1.2.840.10040.4.3', '1.2.840.113549.1.1.5'), 'bad signature algorithm')
            (root / 'signature').write_bytes(signature[1])
            subprocess.run(['openssl', 'dgst', '-sha1', '-verify', str(root / 'public.pem'),
                            '-signature', str(root / 'signature')], input=signed, check=True)
            count += 1
        check(count > 0, 'empty signature chain')


def verify(path, pkg_path, signed):
    raw = path.read_bytes()
    uid1, uid2, uid3, crc = struct.unpack_from('<4I', raw)
    check((uid1, uid2) == (0x10201a7a, 0), 'unknown SISX format')
    check(crc == (binascii.crc_hqx(raw[:12:2], 0) | binascii.crc_hqx(raw[1:12:2], 0) << 16), 'invalid UID CRC')
    contents = list(fields(one(raw[16:], 12)))
    check([f[0] for f in contents] == [34, 35, 3, 30], 'unexpected contents')
    for cs, item in zip(contents[:2], contents[2:]):
        check(int.from_bytes(cs[1], 'little') == binascii.crc_hqx(item[3], 0), 'invalid SIS CRC')
    controller = one(unpack(contents[2][1]), 13)
    ctl = list(fields(controller))
    chains = [i for i in ctl if i[0] == 39]
    check(bool(chains) == signed, 'unexpected signing state')
    for chain in chains:
        verify_signature(chain[1], controller[:chain[2]])
    check(ctl[-1][0] == 40 and word(ctl[-1][1]) == 0, 'invalid data index')
    metadata_uid = next(fields(ctl[0][1]))
    check(metadata_uid[0] == 9 and word(metadata_uid[1]) == uid3, 'controller UID differs')
    install = next(f[1] for f in ctl if f[0] == 28)
    descriptions = list(array(next(fields(install))[3], 24))
    units = list(array(contents[3][1], 31))
    check(len(units) == 1, 'expected one data unit')
    payloads = list(array(units[0], 32))
    manifest = pkg_path.read_text(encoding='utf-8-sig')
    package_id = re.search(r'^#\s*\{[^}]+\}\s*,\s*\(([^)]+)\)', manifest, re.M)
    check(package_id and int(package_id[1], 0) == uid3, 'PKG UID differs')
    mappings = re.findall(r'^\s*"([^"]+)"\s*-\s*"([^"]+)"', manifest, re.M)
    check(len(payloads) == len(descriptions) == len(mappings), 'wrong number of files')
    for index, (desc, (src, dest)) in enumerate(zip(descriptions, mappings)):
        entries = list(fields(desc[:-28]))
        op, options, packed, length, slot = struct.unpack('<IIQQI', desc[-28:])
        check((op, options, slot) == (1, 0, index), 'invalid install operation')
        check(entries[0][0] == 1 and entries[0][1].decode('utf-16le') == dest, 'destination differs')
        check(entries[-1][0] == 25 and word(entries[-1][1]) == 1, 'wrong file hash type')
        blob = one(payloads[slot], 3)
        data = unpack(blob)
        check(len(data) == length and len(blob) - 12 == packed, 'file sizes differ')
        check(hashlib.sha1(data).digest() == one(entries[-1][1][4:], 37), f'invalid SHA-1 for {dest}')
        check(data == (pkg_path.parent / src).read_bytes(), f'payload differs from {src}')
        print(f'{len(data):8}  {dest}')
    print(f'{path.name}: {len(mappings)} verified files, {len(chains)} verified signatures, UID {uid3:08x}')


if __name__ == '__main__':
    args = argparse.ArgumentParser()
    args.add_argument('sisx', type=Path)
    args.add_argument('pkg', type=Path)
    args.add_argument('--signed', action='store_true')
    ns = args.parse_args()
    verify(ns.sisx, ns.pkg, ns.signed)
