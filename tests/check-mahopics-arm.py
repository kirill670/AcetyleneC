import argparse
import io
import struct
import zlib
from pathlib import Path

from PIL import Image
from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_ARM
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R4, UC_ARM_REG_SP


def words(data, at, n):
    return struct.unpack_from(f'<{n}I', data, at)


def pack(*values):
    return struct.pack(f'<{len(values)}I', *(v & 0xffffffff for v in values))


def symbols(elf):
    offset, = words(elf, 32, 1)
    count, = struct.unpack_from('<H', elf, 48)
    sections = [words(elf, offset + i * 40, 10) for i in range(count)]
    table = next(s for s in sections if s[1] == 2)
    names = sections[table[6]]
    strings = elf[names[4]:names[4] + names[5]]
    result = {}
    for n, value, _, _, _, section in struct.iter_unpack('<IIIBBH', elf[table[4]:table[4] + table[5]]):
        if section == 1 and n:
            result[strings[n:strings.index(0, n)].decode('ascii')] = value
    return result


class Machine:
    def __init__(self, base, maps):
        image = base.with_suffix('.e32').read_bytes()
        elf = base.with_suffix('.elf').read_bytes()
        self.sym = symbols(elf)
        code_size, data_size = words(image, 48, 2)
        code_base, data_base, dlls = words(image, 76, 3)
        code_off, data_off, imp, cr, dr = words(image, 100, 5)
        self.cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        self.code = 0x100000
        self.storage = 0x300000
        self.stack = 0x8ff000
        self.heap = 0x1000000
        self.traps = {}
        self.events = []
        self.streams = {}
        self.result = None
        self.cpu.mem_map(self.code, (code_size + 4095) & ~4095)
        self.cpu.mem_write(self.code, image[code_off:code_off + code_size])
        self.cpu.mem_map(self.storage, max(4096, (data_size + words(image, 68, 1)[0] + 4095) & ~4095))
        if data_size:
            self.cpu.mem_write(self.storage, image[data_off:data_off + data_size])
        self.cpu.mem_map(0x500000, 0x400000)
        self.cpu.mem_map(self.heap, 0x1000000)
        self.cpu.mem_map(0x400000, 0x20000)
        for reloc, address in ((cr, self.code), (dr, self.storage)):
            if not reloc:
                continue
            end = reloc + 8 + words(image, reloc, 1)[0]
            pos = reloc + 8
            while pos < end:
                page, length = words(image, pos, 2)
                for record, in struct.iter_unpack('<H', image[pos + 8:pos + length]):
                    if not record:
                        continue
                    target = address + page + (record & 4095)
                    delta = self.code - code_base if record >> 12 == 1 else self.storage - data_base
                    self.cpu.mem_write(target, pack(self.read(target) + delta))
                pos += length
        self.sym = {k: v + self.code - code_base for k, v in self.sym.items()}
        pos = imp + 4
        for _ in range(dlls):
            name_at, count = words(image, pos, 2)
            pos += 8
            dll = image[imp + name_at:image.index(0, imp + name_at)].decode('ascii')
            library = (maps / (dll.split('{')[0].lower() + '.imports')).read_text().splitlines()
            assert library[0].lower() == dll.lower()
            ordinal_names = {int(row.split()[0]): row.split()[2] for row in library[1:]}
            for site in words(image, pos, count):
                ordinal = self.read(self.code + site)
                name = ordinal_names[ordinal]
                trap = 0x400000 + 8 * len(self.traps)
                self.traps[trap] = name
                self.cpu.mem_write(trap, b'\x70\x47')
                self.cpu.mem_write(self.code + site, pack(trap | 1))
            pos += count * 4
        self.cpu.hook_add(UC_HOOK_CODE, self.external, begin=0x400000, end=0x40ffff)

    def read(self, address):
        return words(self.cpu.mem_read(address, 4), 0, 1)[0]

    def external(self, cpu, address, size, _):
        name = self.traps[address]
        args = [cpu.reg_read(reg) for reg in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
        a, b, c, d = args
        result = 0
        if name == '_ZN4User5AllocEi':
            result = self.heap
            self.heap += (a + 7) & ~7
            assert self.heap < 0x2000000
        elif name == '_ZN4User4FreeEPv':
            pass
        elif name in ('memcpy', 'memmove', 'memset'):
            raw = bytes([b & 255]) * c if name == 'memset' else bytes(cpu.mem_read(b, c))
            if raw:
                cpu.mem_write(a, raw)
            result = a
        elif name == 'memcmp':
            x, y = cpu.mem_read(a, c), cpu.mem_read(b, c)
            result = (x > y) - (x < y)
        elif name in ('__aeabi_idivmod', '__aeabi_uidivmod'):
            if name == '__aeabi_idivmod':
                a, b = struct.unpack('<ii', pack(a, b))
            result = abs(a) // abs(b) * (-1 if (a < 0) != (b < 0) else 1)
            cpu.reg_write(UC_ARM_REG_R1, (a - result * b) & 0xffffffff)
        elif name == '__aeabi_uldivmod':
            q, r = divmod(a | b << 32, c | d << 32)
            result = q
            cpu.reg_write(UC_ARM_REG_R1, q >> 32)
            cpu.reg_write(UC_ARM_REG_R2, r & 0xffffffff)
            cpu.reg_write(UC_ARM_REG_R3, r >> 32)
        elif name == 'crc32':
            result = zlib.crc32(cpu.mem_read(b, c), a)
        elif name == 'inflateInit_':
            assert c == 56
            self.streams[a] = zlib.decompressobj()
        elif name == 'inflate':
            src, available, in_total, dst, room, out_total = words(cpu.mem_read(a, 24), 0, 6)
            stream = self.streams[a]
            raw = stream.decompress(cpu.mem_read(src, available), room)
            used = available - len(stream.unconsumed_tail) - len(stream.unused_data)
            if raw:
                cpu.mem_write(dst, raw)
            cpu.mem_write(a, pack(src + used, available - used, in_total + used,
                                  dst + len(raw), room - len(raw), out_total + len(raw)))
            result = int(stream.eof)
        elif name == 'inflateEnd':
            del self.streams[a]
        elif name in ('_ZN8UserHeap15SetupThreadHeapEiR24SStdEpocThreadCreateInfo',
                       '_ZN23TCppRTExceptionsGlobalsC1Ev', '_ZN4User11InitProcessEv'):
            self.events.append(name)
        elif name == '_ZN4User4ExitEi':
            self.result = a
            cpu.emu_stop()
        else:
            raise ValueError(f'unexpected platform call {name}')
        cpu.reg_write(UC_ARM_REG_R0, result & 0xffffffff)

    def decode(self, raw, max_w, max_h, cancel=0):
        self.cpu.mem_write(0x500000, raw)
        self.cpu.mem_write(0x600000, bytes(20))
        self.cpu.mem_write(0x600100, pack(cancel))
        self.cpu.mem_write(self.stack, pack(max_h, 0x600100))
        self.cpu.reg_write(UC_ARM_REG_SP, self.stack)
        self.cpu.reg_write(UC_ARM_REG_LR, 0x410000)
        for reg, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3),
                              (0x600000, 0x500000, len(raw), max_w)):
            self.cpu.reg_write(reg, value)
        self.cpu.emu_start(self.sym['picture_decode'], 0x410000, count=100000000)
        assert self.cpu.reg_read(UC_ARM_REG_PC) == 0x410000
        error = self.cpu.reg_read(UC_ARM_REG_R0)
        pixels, w, h, ow, oh = words(self.cpu.mem_read(0x600000, 20), 0, 5)
        if error:
            assert not pixels
            return error, (), b''
        colors = words(self.cpu.mem_read(pixels, 4 * w * h), 0, w * h)
        return error, (w, h, ow, oh), bytes(channel for p in colors for channel in (p >> 16, (p >> 8) & 255, p & 255))

    def thread(self):
        self.cpu.mem_write(0x410100, bytes.fromhex('07307047'))
        self.cpu.mem_write(self.stack, pack(0, 0, 0x410101, 35))
        self.cpu.reg_write(UC_ARM_REG_SP, self.stack)
        self.cpu.reg_write(UC_ARM_REG_R4, 1)
        self.cpu.emu_start(self.sym['_E32Startup'], 0x410000, count=20000)
        assert self.result == 42 and len(self.events) == 2


def main():
    args = argparse.ArgumentParser()
    args.add_argument('image', type=Path)
    args.add_argument('imports', type=Path)
    options = args.parse_args()
    vm = Machine(options.image, options.imports)
    vm.thread()
    image = Image.new('RGB', (32, 16))
    image.putdata([(x * 7, y * 13, 30 + x * 2 + y) for y in range(16) for x in range(32)])
    for fmt, options in [('BMP', {}), ('PNG', {}), ('JPEG', {'subsampling': 0, 'quality': 92}),
                         ('JPEG', {'progressive': True, 'subsampling': 0, 'quality': 92})]:
        buf = io.BytesIO()
        image.save(buf, fmt, **options)
        raw = buf.getvalue()
        reference = Image.open(io.BytesIO(raw)).convert('RGB')
        result, dims, pixels = vm.decode(raw, 32, 16)
        assert result == 0 and dims == (32, 16, 32, 16), (fmt, result, dims)
        error = max(abs(a - b) for a, b in zip(pixels, reference.tobytes()))
        assert error <= (5 if fmt == 'JPEG' else 0), (fmt, error)
        if fmt == 'JPEG':
            result, dims, pixels = vm.decode(raw, 8, 4)
            assert result == 0 and dims == (8, 4, 32, 16)
            diff = max(abs(a - b) for a, b in zip(pixels, reference.resize((8, 4), Image.Resampling.BOX).tobytes()))
            assert diff <= 9, diff
        print(f'{fmt} {options}: ARM pixel comparison passed, max channel difference {error}')
    assert vm.decode(b'BM', 32, 16)[0] == 1
    assert vm.decode(b'BM', 32, 16, cancel=1)[0] == 4
    print('E32 rebasing, imported Thumb calls, worker startup, damaged and cancelled inputs passed')


if __name__ == '__main__':
    main()
