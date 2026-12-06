#include "link.h"
#include <errno.h>

Image img;
Options opt;
Object *objects;
Symbol *symbols[HASH_SIZE];

u32 uint_arg(const char *text)
{
    char *end;
    unsigned long n;
    errno = 0;
    n = strtoul(text, &end, 0);
    if (!*text || *text == '-' || *end || errno)
        ac_die("invalid unsigned integer: %s", text);
    return (u32)n;
}

Symbol *symbol(const char *name)
{
    unsigned h = 5381;
    const unsigned char *p = (const unsigned char *)name;
    Symbol **s;
    while (*p)
        h = (h * 33) ^ *p++;
    for (s = &symbols[h % HASH_SIZE]; *s; s = &(*s)->next)
        if (!strcmp((*s)->name, name))
            return *s;
    *s = ac_calloc(1, sizeof(**s));
    (*s)->name = ac_strdup(name);
    return *s;
}

static void library(const StrVec *dirs, const char *name)
{
    char path[1024], stem[256];
    const char *end = strchr(name, '{');
    int i;
    size_t n = end ? (size_t)(end - name) : strlen(name);
    if (strpbrk(name, "/\\") || n >= sizeof(stem))
        ac_die("invalid library name %s", name);
    memcpy(stem, name, n);
    stem[n] = 0;
    for (i = 0; i < dirs->count; i++) {
        FILE *f;
        snprintf(path, sizeof(path), "%s/%s.imports", dirs->items[i], stem);
        f = fopen(path, "rb");
        if (f) {
            fclose(f);
            read_imports(path);
            return;
        }
    }
    ac_die("cannot find import map for %s", name);
}

void save_output(const char *path, const Buf *b)
{
    if (ac_write_file(path, b->data, b->len))
        ac_die("cannot write %s", path);
}

static void capabilities(const char *arg)
{
    static const char *names[] = {"TCB","CommDD","PowerMgmt","MultimediaDD","ReadDeviceData",
        "WriteDeviceData","DRM","TrustedUI","ProtServ","DiskAdmin","NetworkControl","AllFiles",
        "SwEvent","NetworkServices","LocalServices","ReadUserData","WriteUserData","Location",
        "SurroundingsDD","UserEnvironment"};
    char *copy = ac_strdup(arg), *p;
    if (!stricmp(arg, "None"))
        return;
    for (p = strtok(copy, "+, |"); p; p = strtok(NULL, "+, |")) {
        unsigned i;
        for (i = 0; i < sizeof(names)/sizeof(*names); i++)
            if (!stricmp(p, names[i]))
                break;
        if (i == sizeof(names)/sizeof(*names))
            ac_die("unknown capability %s", p);
        opt.caps[0] |= 1u << i;
    }
    free(copy);
}

int main(int argc, char **argv)
{
    StrVec dirs = {0}, libs = {0};
    int i, map = 0, explicit_sid = 0;
    opt.heap = 0x1000;
    opt.heapmax = 0x100000;
    opt.stack = 0x8000;
    img.base[TEXT] = 0x8000;
    img.base[DATA] = 0x40000000;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i+1 < argc ? argv[i+1] : NULL;
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            puts("acetylene-ld -L imports -l name objects... [-o image.elf] [--e32 image.e32]\n"
                 "  -e symbol --uid2 n --uid3 n --sid n --vid n --heap n --heapmax n --stack n --caps names\n"
                 "  --dll --def exports.def --dso import.dso --linkas versioned-dll-name");
            return 0;
        } else if (!strncmp(a, "-L", 2) && (a[2] || v)) sv_push(&dirs, a[2] ? a+2 : argv[++i]);
        else if (!strncmp(a, "-l", 2) && (a[2] || v)) sv_push(&libs, a[2] ? a+2 : argv[++i]);
        else if (!strcmp(a, "-o") && v) opt.elf = argv[++i];
        else if (!strcmp(a, "--e32") && v) opt.image = argv[++i];
        else if ((!strcmp(a, "-e") || !strcmp(a, "--entry")) && v) opt.entry = argv[++i];
        else if (!strcmp(a, "--base") && v) img.base[TEXT] = uint_arg(argv[++i]);
        else if (!strcmp(a, "--uid2") && v) opt.uid2 = uint_arg(argv[++i]);
        else if (!strcmp(a, "--uid3") && v) opt.uid3 = uint_arg(argv[++i]);
        else if (!strcmp(a, "--sid") && v) { opt.sid = uint_arg(argv[++i]); explicit_sid = 1; }
        else if (!strcmp(a, "--vid") && v) opt.vid = uint_arg(argv[++i]);
        else if (!strcmp(a, "--heap") && v) opt.heap = uint_arg(argv[++i]);
        else if (!strcmp(a, "--heapmax") && v) opt.heapmax = uint_arg(argv[++i]);
        else if (!strcmp(a, "--stack") && v) opt.stack = uint_arg(argv[++i]);
        else if (!strcmp(a, "--caps") && v) capabilities(argv[++i]);
        else if (!strcmp(a, "--dll")) opt.dll = 1;
        else if (!strcmp(a, "--def") && v) opt.def = argv[++i];
        else if (!strcmp(a, "--dso") && v) opt.dso = argv[++i];
        else if (!strcmp(a, "--linkas") && v) opt.linkas = argv[++i];
        else if (!strcmp(a, "--map") || !strcmp(a, "-v")) map = 1;
        else if (a[0] == '-') ac_die("unknown or incomplete option %s", a);
        else if (ac_has_ext(a, ".imports")) read_imports(a);
        else read_object(a);
    }
    if (!objects || (!opt.elf && !opt.image))
        ac_die("supply ARM objects and an output path (see --help)");
    if (opt.heap > opt.heapmax || opt.heapmax > 0x7fffffffu || !opt.stack || opt.stack > 0x7fffffffu)
        ac_die("invalid heap or stack size");
    if (opt.dso && (!opt.dll || !opt.linkas))
        ac_die("--dso needs --dll and --linkas");
    for (i = 0; i < libs.count; i++)
        library(&dirs, libs.items[i]);
    if (!opt.entry) opt.entry = opt.dll ? "E32Dll" : "_E32Startup";
    if (!opt.uid2) opt.uid2 = opt.dll ? 0x1000008d : 0x100039ce;
    if (!explicit_sid) opt.sid = opt.uid3;
    layout_image();
    relocate_objects();
    if (opt.elf) write_elf(opt.elf);
    if (opt.image) write_e32(opt.image);
    if (opt.dso) write_dso(opt.dso, opt.linkas);
    if (opt.def) {
        Buf b = {0};
        size_t k;
        buf_put(&b, "EXPORTS\n", 8);
        for (k = 0; k < img.nexport; k++) {
            char tail[64];
            Symbol *s = img.exports[k];
            int n = snprintf(tail, sizeof(tail), " @ %u NONAME%s\n", (unsigned)k+1, s->type == 1 ? " DATA" : "");
            buf_put(&b, s->name, strlen(s->name));
            buf_put(&b, tail, n);
        }
        save_output(opt.def, &b);
        buf_free(&b);
    }
    if (map)
        printf("code %u, data %u, bss %u, %u imports in %d DLLs, %u exports, entry %08x\n",
               (unsigned)img.bytes[TEXT].len, (unsigned)img.bytes[DATA].len, img.bss,
               (unsigned)img.nimport, img.dlls.count, (unsigned)img.nexport, img.entry);
    return 0;
}
