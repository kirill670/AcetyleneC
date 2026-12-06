import argparse
import pathlib
import struct


def callable_exports(path):
    data = path.read_bytes()
    if data[:8] != b'!<arch>\n' or data[8:24].strip() != b'/':
        raise ValueError(f'{path}: archive symbol index missing')
    size = int(data[56:66])
    index = data[68:68 + size]
    count, = struct.unpack_from('>I', index)
    names = index[4 + 4 * count:].split(b'\0')
    if len(index) != size or len(names) < count + 1:
        raise ValueError(f'{path}: truncated symbol index')
    return {entry.decode('ascii') for entry in names[:count]}


def imports(path):
    data = path.read_bytes()
    if data[:6] != b'\x7fELF\x01\x01' or struct.unpack_from('<HH', data, 16) != (3, 40):
        raise ValueError(f'{path}: expected little-endian ARM ELF DSO')
    shoff, = struct.unpack_from('<I', data, 32)
    size, count, _ = struct.unpack_from('<HHH', data, 46)
    sections = [struct.unpack_from('<10I', data, shoff + i * size) for i in range(count)]
    symbols = next(s for s in sections if s[1] == 11)
    strings = sections[symbols[6]]
    names = data[strings[4]:strings[4] + strings[5]]

    def name(at):
        return names[at:names.index(0, at)].decode('ascii')

    versions = next(s for s in sections if s[1] == 0x6ffffffd)
    pos = versions[4]
    while True:
        _, flags, _, _, _, aux, step = struct.unpack_from('<4H3I', data, pos)
        if not flags & 1:
            dll = name(struct.unpack_from('<I', data, pos + aux)[0])
            break
        if not step:
            raise ValueError(f'{path}: DLL version name missing')
        pos += step
    lines = [dll]
    callables = None
    for pos in range(symbols[4] + 16, symbols[4] + symbols[5], 16):
        string, value, _, info, _, index = struct.unpack_from('<IIIBBH', data, pos)
        symbol_type = info & 15
        if index == 0 or index >= len(sections) or symbol_type not in (0, 1, 2):
            continue
        symbol_name = name(string)
        if symbol_type == 0:
            if callables is None:
                callables = callable_exports(path.with_suffix('.lib'))
            if symbol_name in callables:
                symbol_type = 2
            elif symbol_name.startswith(('_ZTI', '_ZTV')):
                symbol_type = 1
            else:
                raise ValueError(f'{path}: cannot classify {symbol_name}')
        section = sections[index]
        offset = value - section[3]
        if not 0 <= offset <= section[5] - 4:
            raise ValueError(f'{path}: bad ordinal address for {name(string)}')
        ordinal, = struct.unpack_from('<I', data, section[4] + offset)
        if not 0 < ordinal <= 65535:
            raise ValueError(f'{path}: bad ordinal {ordinal}')
        kind = 'D' if symbol_type == 1 else 'F'
        lines.append(f'{ordinal} {kind} {symbol_name}')
    return '\n'.join(lines) + '\n'


def main():
    parser = argparse.ArgumentParser(description='Extract symbol names and ordinals from Symbian import DSOs')
    parser.add_argument('library_dir', type=pathlib.Path)
    parser.add_argument('output_dir', type=pathlib.Path)
    args = parser.parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    total = 0
    for path in sorted(args.library_dir.glob('*.dso')):
        alias = path.stem.split('{')[0]
        if path.stem != alias and (path.parent / (alias + '.dso')).is_file():
            if path.read_bytes() == (path.parent / (alias + '.dso')).read_bytes():
                continue
        (args.output_dir / (path.stem + '.imports')).write_bytes(imports(path).encode('ascii'))
        total += 1
    if not total:
        raise SystemExit('no import DSOs found')
    print(f'{args.output_dir}: {total} import maps')


if __name__ == '__main__':
    main()
