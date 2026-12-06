#include "ide.h"
#include <ctype.h>
#include <stdarg.h>

static int append(Buf *buf, const char *format, ...)
{
    va_list ap;
    int n;
    va_start(ap,format);
    n=vsnprintf(NULL,0,format,ap);
    va_end(ap);
    if (n<0 || buf->len+(size_t)n>=32760) return 0;
    buf_reserve(buf,(size_t)n+1);
    va_start(ap,format);
    vsnprintf((char *)buf->data+buf->len,(size_t)n+1,format,ap);
    va_end(ap);
    buf->len+=(size_t)n;
    return 1;
}

void ide_sdk_root(char root[MAX_PATH])
{
    char exe[MAX_PATH], *p;
    GetModuleFileNameA(NULL,exe,sizeof(exe));
    p=strrchr(exe,'\\');
    if (p) strcpy(p,"\\..\\..");
    GetFullPathNameA(exe,MAX_PATH,root,NULL);
}

void ide_project_file(const char *rel,char *out,int cap)
{
    char dir[MAX_PATH],root[MAX_PATH];
    const char *base;
    if (rel[0]=='/' || rel[0]=='\\' || (rel[0] && rel[1]==':')) {
        snprintf(out,cap,"%s",rel);
        return;
    }
    snprintf(dir,sizeof(dir),"%s",g_ide.proj.project_path);
    base=ac_basename(dir);
    dir[base-dir]=0;
    snprintf(out,cap,"%s%s",dir,rel);
    if (GetFileAttributesA(out)==INVALID_FILE_ATTRIBUTES) {
        char candidate[1024];
        ide_sdk_root(root);
        snprintf(candidate,sizeof(candidate),"%s\\%s",root,rel);
        if (GetFileAttributesA(candidate)!=INVALID_FILE_ATTRIBUTES) snprintf(out,cap,"%s",candidate);
    }
}

static int fail(const char *message)
{
    add_msg("%s",message);
    ide_set_status("%s",message);
    return 0;
}

static int invoke(Buf *cmd,const char *stage)
{
    int code;
    buf_u8(cmd,0);
    buf_put(&g_ide.build_log,cmd->data,cmd->len-1);
    buf_u8(&g_ide.build_log,'\n');
    ide_set_status("%s",stage);
    UpdateWindow(g_ide.hwnd);
    code=run_capture((char *)cmd->data,NULL,0);
    cmd->len=0;
    if (code) {
        add_msg("%s failed (exit %d)",stage,code);
        ide_set_status("%s failed",stage);
    }
    return code==0;
}

static int valid_name(const char *s)
{
    return *s && !strpbrk(s,"\\/:*?\"<>|\r\n") && strcmp(s,".") && strcmp(s,"..");
}

int ide_native_build(void)
{
    Project *p=&g_ide.proj;
    char root[MAX_PATH],bin[512],source[1024],obj[640],gen[640],stage[300];
    char dir[768],*base;
    int i, start=p->is_dll ? 0 : -1;
    Buf cmd={0}, objects={0};
    Doc *active=doc_active();
    int count=p->sources.count, success=0;
    if (!count && !active) return fail("Open a project or a source file to build");
    if (!valid_name(p->name)) return fail("Invalid project name");
    if (!strcmp(p->target,"s60v3")) strcpy(p->target,"s60v30");
    if (strcmp(p->target,"s60v30") && strcmp(p->target,"s60v31") &&
        strcmp(p->target,"s60v32") && strcmp(p->target,"s60v5")) return fail("Unknown S60 target");
    ide_sdk_root(root);
    snprintf(bin,sizeof(bin),"%s\\build\\bin",root);
    snprintf(dir,sizeof(dir),"%s",p->project_path[0] ? p->project_path : active->path);
    base=(char *)ac_basename(dir);
    strcpy(base,"build");
    if (strlen(dir)>=sizeof(p->out_dir)) return fail("Build directory name is too long");
    strcpy(p->out_dir,dir);
    if (!CreateDirectoryA(dir,NULL) && GetLastError()!=ERROR_ALREADY_EXISTS) return fail("Cannot create build directory");
    for (i=start;i<(count ? count : 1);i++) {
        const char *input=source;
        if (i<0) snprintf(source,sizeof(source),"%s\\sdk\\runtime\\startup.c",root);
        else if (count) ide_project_file(p->sources.items[i],source,sizeof(source));
        else if (active && active->path) snprintf(source,sizeof(source),"%s",active->path);
        else { fail("Save the source before building"); goto done; }
        snprintf(obj,sizeof(obj),"%s\\%s.%d.o",dir,p->name,i+1);
        if (ac_has_ext(source,".cpp") || ac_has_ext(source,".cc") || ac_has_ext(source,".cxx")) {
            snprintf(gen,sizeof(gen),"%s\\%s.%d.gen.c",dir,p->name,i+1);
            append(&cmd,"\"%s\\acetylene-cxx.exe\" \"%s\" -o \"%s\"",bin,source,gen);
            if (!invoke(&cmd,"Translate C++")) goto done;
            input=gen;
        }
        snprintf(stage,sizeof(stage),"Compile %s",ac_basename(source));
        append(&cmd,"\"%s\\acetylene-cc.exe\" -nostdinc -I\"%s\\sdk\\include\" -I\"%s\\sdk\\include\\tcc\" -c \"%s\" -o \"%s\"",
               bin,root,root,input,obj);
        if (!invoke(&cmd,stage)) goto done;
        if (!append(&objects," \"%s\"",obj)) { fail("Too many inputs for a Windows command line"); goto done; }
    }
    buf_u8(&objects,0);
    append(&cmd,"\"%s\\acetylene-ld.exe\" --map -L \"%s\\sdk\\targets\\%s\\imports\" -o \"%s\\%s.elf\" --e32 \"%s\\%s.e32\"",
           bin,root,p->target,dir,p->name,dir,p->name);
    append(&cmd," --uid3 \"%s\" --heap %d --heapmax %d --stack %d --caps \"%s\"",
           p->uid3,p->heap,p->heapmax,p->stack,p->caps[0] ? p->caps : "None");
    if (p->is_dll) append(&cmd," --dll --def \"%s\\%s.def\" --dso \"%s\\%s.dso\" --linkas \"%s{000a0000}[%08lx].dll\"",
                          dir,p->name,dir,p->name,p->name,strtoul(p->uid3,NULL,0));
    if (!append(&cmd,"%s",objects.data)) { fail("Link command too long"); goto done; }
    for (i=0;i<p->libs.count;i++) {
        if (!valid_name(p->libs.items[i]) || !append(&cmd," -l \"%s\"",p->libs.items[i])) {
            fail("Invalid project library"); goto done;
        }
    }
    if (!append(&cmd," -lestlib -leuser -ldrtaeabi") || !invoke(&cmd,"Link E32")) goto done;
    snprintf(source,sizeof(source),"%s\\%s.e32",dir,p->name);
    plugins_fire(4,source);
    ide_set_status("Built %s.e32",p->name);
    success=1;
done:
    buf_free(&cmd); buf_free(&objects);
    return success;
}

static int package_source(char *path,int cap)
{
    Project *p=&g_ide.proj;
    Buf pkg={0};
    int i,ok;
    if (p->pkg[0]) { ide_project_file(p->pkg,path,cap); return 1; }
    snprintf(path,cap,"%s\\%s.pkg",p->out_dir,p->name);
    append(&pkg,"&EN\n#{\"%s\"},(%s),1,0,0\n%%{\"iXlinx Corporation\"}\n:\"iXlinx Corporation\"\n",
           p->name,p->uid3);
    append(&pkg,"[%s],0,0,0,{\"Series60ProductID\"}\n",
           !strcmp(p->target,"s60v32") ? "0x102752ae" : !strcmp(p->target,"s60v5") ? "0x1028315f" :
           !strcmp(p->target,"s60v31") ? "0x102032be" : "0x101f7961");
    append(&pkg,"\"%s.e32\"-\"!:\\sys\\bin\\%s.%s\"\n",p->name,p->name,p->is_dll ? "dll" : "exe");
    for (i=0;i<p->files.count;i++) {
        const char *mapping=p->files.items[i], *sep=strchr(mapping,'|');
        char rel[MAX_PATH],full[1024];
        if (!sep || sep==mapping || sep-mapping>=sizeof(rel) || !sep[1]) {
            buf_free(&pkg); return fail("Expected file=source|destination");
        }
        memcpy(rel,mapping,sep-mapping); rel[sep-mapping]=0;
        ide_project_file(rel,full,sizeof(full));
        if (!append(&pkg,"\"%s\"-\"%s\"\n",full,sep+1)) {
            buf_free(&pkg); return fail("Package manifest too large");
        }
    }
    ok=!ac_write_file(path,pkg.data,pkg.len);
    buf_free(&pkg);
    return ok ? 1 : fail("Cannot write package manifest");
}

void ide_native_package(int sign)
{
    Project *p=&g_ide.proj;
    char root[MAX_PATH],pkg[1024],out[768];
    Buf cmd={0};
    g_ide.last_sisx[0]=0;
    if (!p->project_path[0]) { fail("Open a project to package it"); return; }
    if (ide_target_is_legacy(p->target)) { fail("SISX requires an S60 3rd or 5th Edition target"); return; }
    ide_build();
    if (!g_ide.build_ok || !package_source(pkg,sizeof(pkg))) return;
    ide_sdk_root(root);
    if (sign && (!g_ide.sign_cert[0] || !g_ide.sign_key[0])) {
        DWORD cer,key;
        snprintf(g_ide.sign_cert,sizeof(g_ide.sign_cert),"%s\\build\\acetylene-dev.cer",root);
        snprintf(g_ide.sign_key,sizeof(g_ide.sign_key),"%s\\build\\acetylene-dev.key",root);
        cer=GetFileAttributesA(g_ide.sign_cert); key=GetFileAttributesA(g_ide.sign_key);
        if ((cer==INVALID_FILE_ATTRIBUTES)!=(key==INVALID_FILE_ATTRIBUTES)) {
            fail("Incomplete development key pair in build"); goto done;
        }
        if (cer==INVALID_FILE_ATTRIBUTES) {
            append(&cmd,"\"%s\\build\\bin\\acetylene-makekeys.exe\" -dsa -name \"AcetyleneC Developer\" \"%s\" \"%s\"",
                   root,g_ide.sign_cert,g_ide.sign_key);
            if (!invoke(&cmd,"Generate development certificate")) goto done;
        }
    }
    snprintf(out,sizeof(out),"%s\\%s%s.sisx",p->out_dir,p->name,sign ? "" : ".unsigned");
    append(&cmd,"\"%s\\build\\bin\\acetylene-sis.exe\" -pkg \"%s\" -o \"%s\"",root,pkg,out);
    if (sign) append(&cmd," -sign \"%s\" \"%s\"",g_ide.sign_cert,g_ide.sign_key);
    if (!invoke(&cmd,sign ? "Sign SISX" : "Package SISX")) goto done;
    snprintf(g_ide.last_sisx,sizeof(g_ide.last_sisx),"%s",out);
    ide_set_status("%s %s",sign ? "Signed" : "Packaged",ac_basename(out));
done:
    buf_free(&cmd);
    InvalidateRect(g_ide.hwnd,NULL,FALSE);
}
