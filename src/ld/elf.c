#include "link.h"

typedef struct {
    const char *name;
    u32 type, flags, address, link, info, alignment, entsize, offset, nameoff;
    Buf data;
    u32 memsize;
} ElfSection;

static u32 string(Buf *b, const char *s)
{
    u32 at = (u32)b->len;
    buf_put(b, s, strlen(s)+1);
    return at;
}

static void elf_symbol(Buf *b, u32 name, u32 value, u32 size, u8 type, u16 index)
{
    buf_u32(b,name); buf_u32(b,value); buf_u32(b,size);
    buf_u8(b,type); buf_u8(b,0); buf_u16(b,index);
}

static void program(u8 *p, u32 type, const ElfSection *s, u32 mem, u32 flags)
{
    wr32(p,type); wr32(p+4,s->offset); wr32(p+8,s->address); wr32(p+12,s->address);
    wr32(p+16,(u32)s->data.len); wr32(p+20,mem); wr32(p+24,flags); wr32(p+28,4);
}

static void elf_file(const char *path, ElfSection *s, int n, int dyn)
{
    Buf out={0};
    int i, names=n-1;
    u32 table;
    u8 *h;
    buf_zeros(&out,52+2*32);
    buf_u8(&s[names].data,0);
    for (i=1;i<n;i++) s[i].nameoff=string(&s[names].data,s[i].name);
    for (i=1;i<n;i++) {
        s[i].offset=(u32)buf_align(&out,s[i].alignment);
        if (s[i].type!=8) buf_put(&out,s[i].data.data,s[i].data.len);
    }
    table=(u32)buf_align(&out,4);
    buf_zeros(&out,n*40);
    for (i=1;i<n;i++) {
        u8 *p=out.data+table+i*40;
        wr32(p,s[i].nameoff); wr32(p+4,s[i].type); wr32(p+8,s[i].flags);
        wr32(p+12,s[i].address); wr32(p+16,s[i].offset);
        wr32(p+20,s[i].type==8 ? s[i].memsize : (u32)s[i].data.len);
        wr32(p+24,s[i].link); wr32(p+28,s[i].info); wr32(p+32,s[i].alignment); wr32(p+36,s[i].entsize);
    }
    h=out.data;
    memcpy(h,"\177ELF\1\1\1",7);
    wr16(h+16,dyn ? 3 : 2); wr16(h+18,40); wr32(h+20,1);
    wr32(h+24,dyn ? 0 : img.entry); wr32(h+28,52); wr32(h+32,table);
    wr32(h+36,0x04000010); wr16(h+40,52); wr16(h+42,32); wr16(h+44,2);
    wr16(h+46,40); wr16(h+48,n); wr16(h+50,names);
    program(h+52,1,&s[1],(u32)s[1].data.len,5);
    if (dyn) program(h+84,2,&s[2],(u32)s[2].data.len,4);
    else program(h+84,1,&s[2],(u32)s[2].data.len+img.bss,6);
    save_output(path,&out);
    buf_free(&out);
}

void write_elf(const char *path)
{
    ElfSection s[]={
        {0},{".text",1,6,0,0,0,4},{".data",1,3,0,0,0,8},{".bss",8,3,0,0,0,8},
        {".symtab",2,0,0,5,1,4,16},{".strtab",3,0,0,0,0,1},{".shstrtab",3,0,0,0,0,1}
    };
    unsigned h;
    s[1].data=img.bytes[TEXT]; s[2].data=img.bytes[DATA];
    s[1].address=img.base[TEXT]; s[2].address=img.base[DATA]; s[3].address=img.base[BSS];
    s[3].memsize=img.bss;
    buf_zeros(&s[4].data,16); buf_u8(&s[5].data,0);
    for (h=0;h<HASH_SIZE;h++) {
        Symbol *g;
        for (g=symbols[h];g;g=g->next) {
            u16 idx=0;
            if (!g->defined && !g->needed) continue;
            if (g->defined) {
                if (g->section==0xfff1) idx=0xfff1;
                else if (g->section==0xfff2) idx=3;
                else idx=g->object->sections[g->section].segment+1;
            } else if (g->type==2 && g->dll) idx=1;
            elf_symbol(&s[4].data,string(&s[5].data,g->name),g->address,g->size,16|g->type,idx);
        }
    }
    elf_file(path,s,7,0);
}

static u32 elf_hash(const char *s)
{
    u32 h=0, top;
    while (*s) {
        h=(h<<4)+(u8)*s++; top=h&0xf0000000u;
        h^=top>>24; h&=~top;
    }
    return h;
}

static void version(Buf *b, int idx, u32 off, const char *name, int first)
{
    buf_u16(b,1); buf_u16(b,first); buf_u16(b,idx); buf_u16(b,1);
    buf_u32(b,elf_hash(name)); buf_u32(b,20); buf_u32(b,first ? 28 : 0);
    buf_u32(b,off); buf_u32(b,0);
}

void write_dso(const char *path, const char *soname)
{
    ElfSection s[]={
        {0},{"ER_RO",1,6,0,0,0,4},{".dynamic",6,2,0,6,0,4,8},
        {".hash",5,2,0,7,0,4,4},{".version_d",0x6ffffffd,2,0,6,2,4},
        {".version",0x6fffffff,2,0,7,0,2,2},{".strtab",3,2,0,0,0,1},
        {".dynsym",11,2,0,6,1,4,16},{".shstrtab",3,0,0,0,0,1}
    };
    size_t i;
    const char *base=ac_basename(path);
    u32 id, dll, n=(u32)img.nexport, offset, tags[]={14,4,5,6,10,11,0x6ffffffc,0x6ffffffd,0x6ffffff0,0};
    u32 values[10];
    buf_u8(&s[6].data,0);
    id=string(&s[6].data,base); dll=string(&s[6].data,soname);
    version(&s[4].data,1,id,base,1); version(&s[4].data,2,dll,soname,0);
    buf_zeros(&s[7].data,16); buf_u16(&s[5].data,0);
    buf_u32(&s[3].data,1); buf_u32(&s[3].data,n+1);
    buf_u32(&s[3].data,n ? 1 : 0); buf_u32(&s[3].data,0);
    for (i=0;i<n;i++) {
        Symbol *g=img.exports[i];
        elf_symbol(&s[7].data,string(&s[6].data,g->name),(u32)i*4,4,16|g->type,1);
        buf_u32(&s[1].data,(u32)i+1); buf_u16(&s[5].data,2);
        buf_u32(&s[3].data,i+1<n ? (u32)i+2 : 0);
    }
    buf_zeros(&s[2].data,sizeof(tags)*2);
    offset=52+64;
    for (i=1;i<=7;i++) {
        offset=(offset+s[i].alignment-1)&~(s[i].alignment-1);
        s[i].offset=offset;
        offset+=(u32)s[i].data.len;
    }
    values[0]=id; values[1]=s[3].offset; values[2]=s[6].offset; values[3]=s[7].offset;
    values[4]=(u32)s[6].data.len; values[5]=16; values[6]=s[4].offset; values[7]=2;
    values[8]=s[5].offset; values[9]=0;
    for (i=0;i<10;i++) { wr32(s[2].data.data+8*i,tags[i]); wr32(s[2].data.data+8*i+4,values[i]); }
    elf_file(path,s,9,1);
}
