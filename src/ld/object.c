#include "link.h"

static const u8 *slice(Object *o, u32 offset, u32 length)
{
    if ((u64)offset + length > o->file.len)
        ac_die("%s: truncated ELF section", o->name);
    return o->file.data + offset;
}

static const u8 *section(Object *o, u32 index)
{
    if (index >= o->nsec)
        ac_die("%s: invalid section index", o->name);
    return slice(o, o->shoff + 40 * index, 40);
}

static const char *sym_name(Object *o, const u8 *s)
{
    u32 pos = rd32(s);
    if (pos >= o->strsize || !memchr(o->file.data + o->strtab + pos, 0, o->strsize - pos))
        ac_die("%s: invalid symbol name", o->name);
    return (char *)o->file.data + o->strtab + pos;
}

void read_object(const char *path)
{
    static Object *last;
    Object *o = ac_calloc(1, sizeof(*o));
    const u8 *h;
    u32 i;
    o->name = ac_strdup(path);
    if (ac_read_file(path, &o->file)) ac_die("cannot open %s", path);
    h = slice(o, 0, 52);
    if (memcmp(h, "\177ELF\1\1\1", 7) || rd16(h+16)!=1 || rd16(h+18)!=40 || rd16(h+46)!=40)
        ac_die("%s: expected little-endian relocatable ARM ELF32", path);
    o->shoff = rd32(h+32);
    o->nsec = rd16(h+48);
    slice(o, o->shoff, o->nsec * 40);
    o->sections = ac_calloc(o->nsec, sizeof(Section));
    for (i = 0; i < o->nsec; i++) {
        const u8 *sh = section(o,i);
        u32 type = rd32(sh+4), flags = rd32(sh+8), len = rd32(sh+20), align = rd32(sh+32);
        Section *s = &o->sections[i];
        s->segment = SEGMENTS;
        if (type != 8) slice(o, rd32(sh+16), len);
        if (type == 2) {
            const u8 *strings = section(o,rd32(sh+24));
            if (rd32(strings+4)!=3 || rd32(sh+36)!=16 || len%16) ac_die("%s: bad symbol table", path);
            o->symtab = rd32(sh+16);
            o->nsym = len/16;
            o->strtab = rd32(strings+16);
            o->strsize = rd32(strings+20);
        }
        if (!(flags & 2)) continue;
        if (!align) align = 1;
        if ((align & (align-1)) || align > 4096) ac_die("%s: unsupported section alignment", path);
        if (flags & 0x400) ac_die("%s: thread-local storage requires an explicit Symbian DLL TLS slot",path);
        s->segment = type == 8 ? BSS : (flags & 1 ? DATA : TEXT);
        s->size = len;
        if (s->segment == BSS) {
            s->offset = (img.bss + align-1) & ~(align-1);
            img.bss = s->offset + len;
        } else {
            Buf *b = &img.bytes[s->segment];
            s->offset = (u32)buf_align(b,align);
            buf_put(b, slice(o,rd32(sh+16),len), len);
        }
    }
    if (!o->nsym) ac_die("%s: missing symbol table",path);
    for (i = 1; i < o->nsym; i++) {
        const u8 *s = slice(o,o->symtab+i*16,16);
        u32 bind=s[12]>>4, idx=rd16(s+14);
        Symbol *g;
        if (!bind) continue;
        g = symbol(sym_name(o,s));
        if (!idx) {
            if (bind!=2) g->needed=1;
            continue;
        }
        if (g->defined && g->section!=0xfff2 && g->bind!=2) {
            if (bind!=2 && idx!=0xfff2) ac_die("%s: duplicate definition of %s",path,g->name);
            continue;
        }
        if (idx==0xfff2 && g->defined && g->size>rd32(s+8)) continue;
        g->defined=1; g->object=o; g->section=idx; g->bind=bind; g->type=s[12]&15;
        g->value=rd32(s+4); g->size=rd32(s+8);
    }
    if (last) last->next=o; else objects=o;
    last=o;
}

void read_imports(const char *path)
{
    Buf b;
    char *dll, *line, *next;
    if (ac_read_file(path,&b)) ac_die("cannot read %s",path);
    buf_u8(&b,0);
    dll=(char *)b.data;
    line=strchr(dll,'\n');
    if (!line) ac_die("%s: missing import map header",path);
    *line++=0;
    dll[strcspn(dll,"\r")]=0;
    if (!*dll) ac_die("%s: missing DLL name",path);
    while (*line) {
        char *end, *name;
        unsigned long ord;
        Symbol *g;
        next=strchr(line,'\n');
        if (next) *next++=0;
        line[strcspn(line,"\r")]=0;
        ord=strtoul(line,&end,10);
        if (!ord || ord>65535 || *end!=' ' || (end[1]!='F' && end[1]!='D') || end[2]!=' ' || !end[3])
            ac_die("%s: invalid import record",path);
        name=end+3;
        g=symbol(name);
        if (!g->defined && !g->dll) {
            g->dll=dll; g->ordinal=(u16)ord; g->type=end[1]=='F' ? 2 : 1;
        }
        if (!next) break;
        line=next;
    }
}

static int by_name(const void *a,const void *b)
{
    return strcmp((*(Symbol *const *)a)->name,(*(Symbol *const *)b)->name);
}

void layout_image(void)
{
    unsigned h;
    Object *o;
    Symbol *entry;
    buf_align(&img.bytes[DATA],8);
    img.base[BSS]=img.base[DATA]+(u32)img.bytes[DATA].len;
    for (o=objects;o;o=o->next) {
        u32 i;
        for (i=0;i<o->nsec;i++) {
            Section *s=&o->sections[i];
            if (s->segment<SEGMENTS) s->address=img.base[s->segment]+s->offset;
        }
    }
    for (h=0;h<HASH_SIZE;h++) {
        Symbol *s;
        for (s=symbols[h];s;s=s->next) {
            if (s->defined) {
                if (s->section==0xfff1) s->address=s->value;
                else if (s->section==0xfff2) {
                    u32 a=s->value ? s->value : 1;
                    if ((a&(a-1)) || a>4096) ac_die("%s: bad common alignment",s->name);
                    img.bss=(img.bss+a-1)&~(a-1);
                    s->address=img.base[BSS]+img.bss; img.bss+=s->size;
                } else {
                    if (s->section>=s->object->nsec) ac_die("%s: bad symbol section",s->name);
                    s->address=s->object->sections[s->section].address+s->value;
                }
                if (opt.dll && (s->type==1 || s->type==2) && strcmp(s->name,opt.entry)) {
                    img.exports=ac_realloc(img.exports,(img.nexport+1)*sizeof(*img.exports));
                    img.exports[img.nexport++]=s;
                }
            } else if (s->needed) {
                if (!s->dll) ac_die("undefined reference: %s",s->name);
                if (s->type==2) {
                    Buf *b=&img.bytes[TEXT];
                    s->slot=(u32)buf_align(b,4);
                    s->address=img.base[TEXT]+s->slot;
                    buf_u32(b,0xe51ff004u);
                    buf_u32(b,s->ordinal);
                    add_import(s->slot+4,s,0);
                }
            }
        }
    }
    entry=symbol(opt.entry);
    if (!entry->defined || entry->section>=entry->object->nsec ||
        entry->object->sections[entry->section].segment!=TEXT) ac_die("missing code entry %s",opt.entry);
    img.entry=entry->address;
    if (img.nexport) {
        size_t i;
        qsort(img.exports,img.nexport,sizeof(*img.exports),by_name);
        buf_align(&img.bytes[TEXT],4);
        buf_u32(&img.bytes[TEXT],(u32)img.nexport);
        img.export_offset=(u32)img.bytes[TEXT].len;
        for (i=0;i<img.nexport;i++) {
            Symbol *g=img.exports[i];
            add_relocation(TEXT,(u32)img.bytes[TEXT].len,g->address>=img.base[DATA] ? DATA : TEXT);
            buf_u32(&img.bytes[TEXT],g->address);
        }
    }
    buf_align(&img.bytes[TEXT],4);
    if ((u64)img.base[TEXT]+img.bytes[TEXT].len>=img.base[DATA])
        ac_die("code and data overlap");
}

void relocate_objects(void)
{
    Object *o;
    for (o=objects;o;o=o->next) {
        u32 i;
        for (i=1;i<o->nsec;i++) {
            const u8 *sh=section(o,i), *r;
            u32 type=rd32(sh+4), step=type==9 ? 8 : 12, size=rd32(sh+20), j, target=rd32(sh+28);
            Section *to;
            if (type!=9 && type!=4) continue;
            if (target>=o->nsec || size%step) ac_die("%s: bad relocation section",o->name);
            to=&o->sections[target];
            if (to->segment==SEGMENTS) continue;
            r=slice(o,rd32(sh+16),size);
            for (j=0;j<size;j+=step) {
                u32 off=rd32(r+j), info=rd32(r+j+4), kind=info&255, idx=info>>8;
                u32 address=0, place=to->address+off, word, result, dest=SEGMENTS;
                const u8 *sym;
                u8 *out;
                i32 a;
                Symbol *g=NULL;
                u16 si;
                if (kind==0 || kind==40) continue;
                if (idx>=o->nsym || (u64)off+4>to->size || to->segment==BSS)
                    ac_die("%s: relocation outside section",o->name);
                sym=slice(o,o->symtab+idx*16,16); si=rd16(sym+14);
                out=img.bytes[to->segment].data+to->offset+off; word=rd32(out);
                if (sym[12]>>4) {
                    g=symbol(sym_name(o,sym)); address=g->address;
                    if (g->defined && g->section!=0xfff1) dest=g->section==0xfff2 ? BSS : g->object->sections[g->section].segment;
                    else if (!g->defined && g->dll && g->type==2) dest=TEXT;
                } else if (si==0xfff1) address=rd32(sym+4);
                else if (si<o->nsec) {dest=o->sections[si].segment; address=o->sections[si].address+rd32(sym+4);}
                else ac_die("%s: invalid local symbol",o->name);
                a=type==4 ? (i32)rd32(r+j+8) : (i32)word;
                if (kind==2 || kind==38) {
                    if (g && !g->defined && g->dll && g->type==1) {
                        if (to->segment!=TEXT) ac_die("%s: E32 data imports require a code literal",g->name);
                        add_import(to->offset+off,g,a); result=g->ordinal|((u32)a<<16);
                    } else {
                        result=address+a;
                        if (dest!=SEGMENTS) add_relocation(to->segment,to->offset+off,dest);
                    }
                } else if (kind==1 || kind==28 || kind==29) {
                    i64 delta;
                    if (type==9) a=(i32)(word<<8)>>6;
                    delta=(i64)(address&~1u)+a-place;
                    if (dest!=TEXT || delta< -33554432 || delta>33554428 || delta%4 || (address&1))
                        ac_die("%s: ARM branch target out of range or wrong instruction set",o->name);
                    result=(word&0xff000000u)|((u32)(delta>>2)&0x00ffffffu);
                } else if (kind==3 || kind==42) {
                    if (dest!=to->segment && !(dest==BSS && to->segment==DATA))
                        ac_die("%s: cross-segment relative relocation %u",o->name,kind);
                    if (kind==42 && type==9) a=(i32)(word<<1)>>1;
                    result=address+a-place;
                    if (kind==42) result=(word&0x80000000u)|(result&0x7fffffffu);
                } else ac_die("%s: unsupported ARM relocation %u at %x (symbol %s)",o->name,kind,off,sym_name(o,sym));
                wr32(out,result);
            }
        }
    }
}
