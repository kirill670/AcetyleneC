#ifndef AC_LINK_H
#define AC_LINK_H

#include "../common/ac.h"

enum { TEXT, DATA, BSS, SEGMENTS };
typedef struct {
    u32 segment, offset, size, address;
} Section;

typedef struct Object {
    Buf file;
    char *name;
    u32 shoff, nsec, symtab, nsym, strtab, strsize;
    Section *sections;
    struct Object *next;
} Object;

typedef struct Symbol {
    char *name;
    Object *object;
    u32 value, size, section, address, slot;
    u16 ordinal;
    u8 type, bind, needed, defined, allocated;
    const char *dll;
    struct Symbol *next;
} Symbol;

typedef struct {
    u32 at;
    u16 kind;
} Relocation;

typedef struct {
    u32 offset, ordinal;
    const char *dll;
} Import;

typedef struct {
    Buf bytes[SEGMENTS];
    u32 base[SEGMENTS], bss, entry;
    Relocation *rel[2];
    size_t nrel[2], caprel[2];
    Import *imports;
    size_t nimport, capimport;
    Symbol **exports;
    size_t nexport;
    u32 export_offset;
    StrVec dlls;
} Image;

typedef struct {
    u32 uid2, uid3, sid, vid, heap, heapmax, stack, caps[2];
    int dll;
    const char *entry, *elf, *image, *def, *dso, *linkas;
} Options;

extern Image img;
extern Options opt;
extern Object *objects;
#define HASH_SIZE 4096
extern Symbol *symbols[HASH_SIZE];
Symbol *symbol(const char *name);
void read_object(const char *path);
void read_imports(const char *path);
void layout_image(void);
void relocate_objects(void);
void add_relocation(int segment, u32 offset, int target);
void add_import(u32 offset, Symbol *sym, i32 addend);
void write_e32(const char *path);
void write_elf(const char *path);
void write_dso(const char *path, const char *soname);
void save_output(const char *path, const Buf *b);
u32 uint_arg(const char *text);

#endif
