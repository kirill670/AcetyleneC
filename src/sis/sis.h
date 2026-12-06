#ifndef AC_SIS_H
#define AC_SIS_H

#include "../sign/ac_crypto.h"

typedef struct {
    char *name, *vendor, *unique, *directory;
    u32 uid, major, minor, build, platform;
    StrVec files, targets;
} Package;

void sis_field(Buf *out, u32 type, const Buf *body);
void sis_string(Buf *out, const char *text);
void sis_array(Buf *out, u32 type, const Buf *elements);
void sis_element(Buf *out, const Buf *element);
void sis_number(Buf *out, u32 type, u32 value);
void sis_signature(Buf *controller, const char *cert, const char *key);
void build_package(const Package *p, const char *out, const char *cert, const char *key);

#endif
