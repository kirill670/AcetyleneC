#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <time.h>
#include "sis.h"
#include "../common/epoc_crc.h"
#include "zlib.h"

void sis_element(Buf *out, const Buf *element)
{
    buf_u32(out,(u32)element->len);
    buf_put(out,element->data,element->len);
    buf_align(out,4);
}

void sis_field(Buf *out, u32 type, const Buf *body)
{
    buf_u32(out,type);
    sis_element(out,body);
}

void sis_array(Buf *out, u32 type, const Buf *items)
{
    Buf b={0};
    buf_u32(&b,type);
    if (items) buf_put(&b,items->data,items->len);
    sis_field(out,2,&b);
    buf_free(&b);
}

static Buf utf16(const char *text)
{
    Buf b={0};
    int len;
    if (!*text) return b;
    len=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,NULL,0);
    if (!len) ac_die("invalid UTF-8 in SIS string");
    buf_zeros(&b,(size_t)len*2);
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,(WCHAR *)b.data,len);
    b.len-=2;
    return b;
}

void sis_string(Buf *out, const char *text)
{
    Buf b=utf16(text);
    sis_field(out,1,&b);
    buf_free(&b);
}

static void strings(Buf *out,const char *value)
{
    Buf b=utf16(value), a={0};
    sis_element(&a,&b); sis_array(out,1,&a);
    buf_free(&a); buf_free(&b);
}

void sis_number(Buf *out, u32 type, u32 n)
{
    Buf b={0};
    buf_u32(&b,n); sis_field(out,type,&b);
    buf_free(&b);
}

static void version(Buf *out,u32 major,u32 minor,u32 build)
{
    Buf b={0};
    buf_u32(&b,major); buf_u32(&b,minor); buf_u32(&b,build);
    sis_field(out,4,&b); buf_free(&b);
}

static void info(Buf *out,const Package *p)
{
    Buf b={0}, date={0}, clock={0}, stamp={0};
    time_t now=time(NULL);
    struct tm *t=gmtime(&now);
    if (!t) ac_die("cannot read build timestamp");
    sis_number(&b,9,p->uid); sis_string(&b,p->unique);
    strings(&b,p->name); strings(&b,p->vendor);
    version(&b,p->major,p->minor,p->build);
    buf_u16(&date,t->tm_year+1900); buf_u8(&date,t->tm_mon); buf_u8(&date,t->tm_mday);
    buf_u8(&clock,t->tm_hour); buf_u8(&clock,t->tm_min); buf_u8(&clock,t->tm_sec);
    sis_field(&stamp,6,&date); sis_field(&stamp,7,&clock); sis_field(&b,8,&stamp);
    buf_u16(&b,0); sis_field(out,14,&b);
    buf_free(&b); buf_free(&date); buf_free(&clock); buf_free(&stamp);
}

static void metadata(Buf *out,const Package *p)
{
    Buf b={0}, deps={0}, dep={0}, range={0}, lang={0}, lang_item={0};
    info(out,p);
    sis_array(&b,33,NULL); sis_field(out,16,&b); b.len=0;
    buf_u32(&lang_item,1); sis_element(&lang,&lang_item);
    sis_array(&b,11,&lang); sis_field(out,15,&b); b.len=0;
    if (p->platform) {
        sis_number(&dep,9,p->platform); version(&range,0,0,0); sis_field(&dep,5,&range);
        strings(&dep,"Series60ProductID"); sis_element(&deps,&dep);
    }
    sis_array(&b,18,&deps); sis_array(&b,18,NULL); sis_field(out,17,&b); b.len=0;
    sis_array(&b,20,NULL); sis_field(out,19,&b);
    buf_free(&b); buf_free(&deps); buf_free(&dep); buf_free(&range); buf_free(&lang); buf_free(&lang_item);
}

static u32 compressed(Buf *out,const Buf *raw)
{
    Buf b={0};
    uLongf n=compressBound((uLong)raw->len);
    int rc;
    buf_zeros(&b,12+n);
    rc=compress2(b.data+12,&n,raw->data ? raw->data : (const u8 *)"",(uLong)raw->len,Z_BEST_COMPRESSION);
    if (rc!=Z_OK) ac_die("zlib compression failed (%d)",rc);
    if (n<raw->len) wr32(b.data,1);
    else { n=(uLong)raw->len; if(n) memcpy(b.data+12,raw->data,n); }
    wr32(b.data+4,(u32)raw->len); b.len=12+n;
    sis_field(out,3,&b); buf_free(&b);
    return n;
}

static void add_file(Buf *descriptions,Buf *files,const Package *p,int index)
{
    Buf raw, fd={0}, desc={0}, hash={0}, blob={0};
    u8 digest[20];
    u32 packed;
    if (ac_read_file(p->files.items[index],&raw)) ac_die("cannot read %s",p->files.items[index]);
    packed=compressed(&fd,&raw);
    sis_element(files,&fd); buf_free(&fd);
    sis_string(&desc,p->targets.items[index]); sis_string(&desc,"");
    if (raw.len>=156 && !memcmp(raw.data+16,"EPOC",4) && (rd32(raw.data+136)||rd32(raw.data+140))) {
        Buf caps={0};
        buf_put(&caps,raw.data+136,rd32(raw.data+140) ? 8 : 4); sis_field(&desc,41,&caps); buf_free(&caps);
    }
    sha1(raw.data,raw.len,digest); buf_put(&blob,digest,20);
    buf_u32(&hash,1); sis_field(&hash,37,&blob); sis_field(&desc,25,&hash);
    buf_u32(&desc,1); buf_u32(&desc,0);
    buf_u32(&desc,packed); buf_u32(&desc,0);
    buf_u32(&desc,(u32)raw.len); buf_u32(&desc,0); buf_u32(&desc,(u32)index);
    sis_element(descriptions,&desc);
    buf_free(&raw); buf_free(&desc); buf_free(&hash); buf_free(&blob);
}

static void checksum(Buf *out,u32 type,const Buf *data)
{
    Buf crc={0}; buf_u16(&crc,epoc_crc16(data->data,data->len,1));
    sis_field(out,type,&crc); buf_free(&crc);
}

void build_package(const Package *p,const char *path,const char *cert,const char *key)
{
    Buf ctl={0}, desc={0}, files={0}, install={0}, unit={0}, units={0}, data={0};
    Buf controller={0}, packed={0}, datafield={0}, contents={0}, out={0};
    char temp[MAX_PATH], dir[MAX_PATH], *base;
    int i;
    metadata(&ctl,p);
    for (i=0;i<p->files.count;i++) add_file(&desc,&files,p,i);
    sis_array(&install,24,&desc); sis_array(&install,13,NULL); sis_array(&install,26,NULL);
    sis_field(&ctl,28,&install);
    if (cert) sis_signature(&ctl,cert,key);
    sis_number(&ctl,40,0); sis_field(&controller,13,&ctl); compressed(&packed,&controller);
    sis_array(&unit,32,&files); sis_element(&units,&unit); sis_array(&data,31,&units);
    sis_field(&datafield,30,&data);
    checksum(&contents,34,&packed); checksum(&contents,35,&datafield);
    buf_put(&contents,packed.data,packed.len); buf_put(&contents,datafield.data,datafield.len);
    buf_u32(&out,0x10201a7a); buf_u32(&out,0); buf_u32(&out,p->uid); buf_u32(&out,epoc_uid_crc(out.data));
    sis_field(&out,12,&contents);
    if (GetFullPathNameA(path,sizeof(dir),dir,&base)>=sizeof(dir) || !base) ac_die("invalid output path");
    *base=0;
    if (!GetTempFileNameA(dir,"sis",0,temp)) ac_die("cannot create package in %s",dir);
    if (ac_write_file(temp,out.data,out.len) || !MoveFileExA(temp,path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
        DeleteFileA(temp); ac_die("cannot write %s",path);
    }
    buf_free(&ctl); buf_free(&desc); buf_free(&files); buf_free(&install); buf_free(&unit); buf_free(&units);
    buf_free(&data); buf_free(&controller); buf_free(&packed); buf_free(&datafield); buf_free(&contents); buf_free(&out);
}
