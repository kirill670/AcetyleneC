#include "link.h"
#include "../common/epoc_crc.h"

void add_import(u32 offset, Symbol *sym, i32 addend)
{
    size_t i;
    Import *imp;
    if (addend < 0 || addend > 65535) ac_die("%s: E32 import addend out of range", sym->name);
    for (i = 0; i < (size_t)img.dlls.count; i++)
        if (!strcmp(img.dlls.items[i], sym->dll)) break;
    if (i == (size_t)img.dlls.count) sv_push(&img.dlls, sym->dll);
    if (img.nimport == img.capimport) {
        img.capimport = img.capimport ? img.capimport * 2 : 32;
        img.imports = ac_realloc(img.imports, img.capimport * sizeof(*imp));
    }
    imp = &img.imports[img.nimport++];
    imp->offset = offset;
    imp->ordinal = sym->ordinal;
    imp->dll = img.dlls.items[i];
}

void add_relocation(int segment, u32 offset, int target)
{
    size_t n = img.nrel[segment]++;
    Relocation *r;
    if (offset & 3) ac_die("unaligned E32 relocation at 0x%x", offset);
    if (n == img.caprel[segment]) {
        img.caprel[segment] = n ? n * 2 : 32;
        img.rel[segment] = ac_realloc(img.rel[segment], img.caprel[segment] * sizeof(*r));
    }
    r = &img.rel[segment][n];
    r->at = offset;
    r->kind = target == TEXT ? 0x1000 : 0x2000;
}

static int by_offset(const void *a, const void *b)
{
    const Relocation *x = a, *y = b;
    return (x->at > y->at) - (x->at < y->at);
}

static u32 reloc_section(Buf *out, int seg)
{
    Relocation *r = img.rel[seg];
    size_t n = img.nrel[seg], i = 0, start;
    if (!n) return 0;
    qsort(r, n, sizeof(*r), by_offset);
    start = out->len;
    buf_u32(out, 0);
    buf_u32(out, (u32)n);
    while (i < n) {
        u32 page = r[i].at & ~4095u;
        size_t block = out->len;
        buf_u32(out, page);
        buf_u32(out, 0);
        do {
            if (i && r[i].at == r[i-1].at) ac_die("duplicate E32 relocation at %x", r[i].at);
            buf_u16(out, r[i].kind | (r[i].at & 4095));
            i++;
        } while (i < n && (r[i].at & ~4095u) == page);
        buf_align(out, 4);
        wr32(out->data + block + 4, (u32)(out->len-block));
    }
    wr32(out->data + start, (u32)(out->len-start-8));
    return (u32)start;
}

static u32 import_section(Buf *out)
{
    int i;
    size_t start = out->len, *names;
    if (!img.dlls.count) return 0;
    names = ac_alloc(img.dlls.count * sizeof(*names));
    buf_u32(out, 0);
    for (i = 0; i < img.dlls.count; i++) {
        size_t j;
        u32 count = 0;
        names[i] = out->len;
        buf_zeros(out, 8);
        for (j = 0; j < img.nimport; j++)
            if (img.imports[j].dll == img.dlls.items[i]) {
                buf_u32(out, img.imports[j].offset);
                count++;
            }
        wr32(out->data + names[i] + 4, count);
    }
    for (i = 0; i < img.dlls.count; i++) {
        wr32(out->data + names[i], (u32)(out->len-start));
        buf_put(out, img.dlls.items[i], strlen(img.dlls.items[i])+1);
    }
    free(names);
    buf_align(out, 4);
    wr32(out->data + start, (u32)(out->len-start));
    return (u32)start;
}

void write_e32(const char *path)
{
    Buf b = {0};
    u8 *h;
    u32 imps, cr, dr, crc = 0, i, data = 0;
    buf_zeros(&b, 156);
    buf_put(&b, img.bytes[TEXT].data, img.bytes[TEXT].len);
    if (img.bytes[DATA].len) {
        data = (u32)b.len;
        buf_put(&b, img.bytes[DATA].data, img.bytes[DATA].len);
    }
    imps = import_section(&b);
    cr = reloc_section(&b,TEXT);
    dr = reloc_section(&b,DATA);
    h = b.data;
    wr32(h, opt.dll ? 0x10000079 : 0x1000007a);
    wr32(h+4,opt.uid2); wr32(h+8,opt.uid3); wr32(h+12,epoc_uid_crc(h));
    memcpy(h+16,"EPOC",4);
    wr32(h+20,0xc90fdaa2); wr32(h+24,0xa0000); wr32(h+32,1);
    wr32(h+44,0x1200002au | (opt.dll ? 1 : 0));
    wr32(h+48,(u32)img.bytes[TEXT].len); wr32(h+52,(u32)img.bytes[DATA].len);
    wr32(h+56,opt.heap); wr32(h+60,opt.heapmax); wr32(h+64,opt.stack); wr32(h+68,img.bss);
    wr32(h+72,img.entry-img.base[TEXT]); wr32(h+76,img.base[TEXT]); wr32(h+80,img.base[DATA]);
    wr32(h+84,img.dlls.count); wr32(h+88,img.nexport ? 156+img.export_offset : 0);
    wr32(h+92,(u32)img.nexport); wr32(h+96,(u32)img.bytes[TEXT].len); wr32(h+100,156);
    wr32(h+104,data); wr32(h+108,imps); wr32(h+112,cr); wr32(h+116,dr);
    wr16(h+120,350); wr16(h+122,0x2001); wr32(h+124,(u32)b.len-156);
    wr32(h+128,opt.sid); wr32(h+132,opt.vid); wr32(h+136,opt.caps[0]); wr32(h+140,opt.caps[1]);
    for (i = 0; i < 156; i++) {
        int bit;
        crc ^= h[i];
        for (bit=0; bit<8; bit++) crc=(crc>>1) ^ ((0u-(crc&1)) & 0xedb88320u);
    }
    wr32(h+20,crc);
    save_output(path,&b);
    buf_free(&b);
}
