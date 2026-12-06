#include "sis.h"
#include <ctype.h>
#include <errno.h>

static void space(char **p)
{
    while (isspace((unsigned char)**p)) ++*p;
}

static void token(char **p, char c)
{
    space(p);
    if (**p!=c) ac_die("expected '%c' near %.60s",c,*p);
    ++*p;
}

static char *quoted(char **p)
{
    char *start, *end;
    token(p,'"');
    start=*p;
    end=strchr(start,'"');
    if (!end) ac_die("unterminated quoted string");
    *end=0;
    *p=end+1;
    return start;
}

static u32 number(char **p)
{
    char *end;
    unsigned long n;
    space(p);
    errno=0;
    n=strtoul(*p,&end,0);
    if (end==*p || **p=='-' || errno) ac_die("invalid integer near %.60s",*p);
    *p=end;
    return n;
}

static void parse(const char *path, Package *pkg)
{
    Buf b;
    char *p,*line,*dir;
    unsigned line_no=0;
    if (ac_read_file(path,&b)) ac_die("cannot open %s",path);
    if (memchr(b.data,0,b.len)) ac_die("%s: expected a UTF-8 PKG",path);
    buf_u8(&b,0);
    pkg->directory=dir=ac_strdup(path);
    dir[(size_t)(ac_basename(path)-path)]=0;
    line=(char *)b.data;
    if (!strncmp(line,"\xef\xbb\xbf",3)) line+=3;
    while (line) {
        char *next=strchr(line,'\n');
        if (next) *next++=0;
        p=line;
        line=next;
        line_no++;
        space(&p);
        if (!*p || *p==';') continue;
        switch (*p++) {
        case '&':
            space(&p);
            if (strncmp(p,"EN",2)) ac_die("%s:%u: expected EN",path,line_no);
            p+=2;
            break;
        case '#':
            token(&p,'{'); pkg->name=quoted(&p); token(&p,'}'); token(&p,',');
            token(&p,'('); pkg->uid=number(&p); token(&p,')'); token(&p,',');
            pkg->major=number(&p); token(&p,','); pkg->minor=number(&p);
            token(&p,','); pkg->build=number(&p);
            break;
        case '%':
            token(&p,'{'); pkg->vendor=quoted(&p); token(&p,'}');
            break;
        case ':':
            pkg->unique=quoted(&p);
            break;
        case '"': {
            char *src,*dst,*full;
            int k;
            p--;
            src=quoted(&p); token(&p,'-'); dst=quoted(&p);
            if (strlen(dst)<4 || dst[1]!=':' || dst[2]!='\\' || !*src)
                ac_die("%s:%u: invalid file mapping",path,line_no);
            for (k=0;k<pkg->targets.count;k++)
                if (!stricmp(dst,pkg->targets.items[k])) ac_die("duplicate destination %s",dst);
            full=ac_alloc(strlen(dir)+strlen(src)+1);
            if (src[0]=='/' || src[0]=='\\' || src[1]==':') strcpy(full,src);
            else { strcpy(full,dir); strcat(full,src); }
            sv_push(&pkg->files,full); sv_push(&pkg->targets,dst);
            free(full);
            break;
        }
        case '[':
            pkg->platform=number(&p); token(&p,']'); token(&p,',');
            if (number(&p)!=0) ac_die("platform dependency expects version 0,0,0");
            token(&p,','); if (number(&p)!=0) ac_die("unsupported platform dependency minor");
            token(&p,','); if (number(&p)!=0) ac_die("unsupported platform dependency build");
            token(&p,','); token(&p,'{'); quoted(&p); token(&p,'}');
            break;
        default: ac_die("%s:%u: unsupported PKG directive",path,line_no);
        }
        space(&p);
        if (*p && *p!=';') ac_die("%s:%u: unexpected text %.50s",path,line_no,p);
    }
    if (!pkg->name || !pkg->uid || !pkg->vendor || !pkg->unique || !pkg->files.count)
        ac_die("%s: expected package identity, vendor and at least one file",path);
}

int main(int argc, char **argv)
{
    Package pkg={0};
    const char *path=NULL,*out=NULL,*cert=NULL,*key=NULL;
    char *derived;
    int i;
    for (i=1;i<argc;i++) {
        const char *a=argv[i];
        if (!strcmp(a,"-pkg") && i+1<argc) path=argv[++i];
        else if (!strcmp(a,"-o") && i+1<argc) out=argv[++i];
        else if (!strcmp(a,"-sign") && i+2<argc) { cert=argv[++i]; key=argv[++i]; }
        else if (!strcmp(a,"-sdk") && i+1<argc) i++;
        else if (!strcmp(a,"-v")) ac_verbose=1;
        else if (!strcmp(a,"--help") || !strcmp(a,"-h")) {
            puts("acetylene-sis -pkg FILE [-o package.sisx] [-sign certificate private-key]");
            return 0;
        } else ac_die("unknown or incomplete option %s",a);
    }
    if (!path) ac_die("missing -pkg FILE");
    parse(path,&pkg);
    if (!out) {
        size_t n=strlen(path);
        if (ac_has_ext(path,".pkg")) n-=4;
        derived=ac_alloc(n+6);
        memcpy(derived,path,n); strcpy(derived+n,".sisx"); out=derived;
    }
    build_package(&pkg,out,cert,key);
    printf("%s: %s (%08x), %d file(s), %s\n",out,pkg.name,pkg.uid,pkg.files.count,cert?"signed":"unsigned");
    return 0;
}
