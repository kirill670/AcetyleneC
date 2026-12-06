#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#include "sis.h"

typedef struct { const u8 *p; size_t len; } Bytes;

static Bytes take(Bytes *s, int tag)
{
    size_t n, count;
    Bytes b;
    if (s->len<2 || *s->p!=tag) ac_die("unexpected DER tag (expected %02x)",tag);
    n=s->p[1]; s->p+=2; s->len-=2;
    if (n&128) {
        count=n&127; n=0;
        if (!count || count>sizeof(size_t) || count>s->len) ac_die("invalid DER length");
        while (count--) { n=n*256+*s->p++; s->len--; }
    }
    if (n>s->len) ac_die("truncated DER value");
    b.p=s->p; b.len=n; s->p+=n; s->len-=n;
    return b;
}

static void integer(Bytes *s, BigNum *v)
{
    Bytes b=take(s,2);
    if (!b.len || (b.p[0]&128) || b.len>AC_BN_LIMBS*4+1) ac_die("invalid key integer");
    bn_from_bytes(v,b.p,b.len);
}

static Buf decode(const char *path, int *dsa)
{
    Buf raw,der={0};
    DWORD len=0;
    if (ac_read_file(path,&raw) || !raw.len) ac_die("cannot read %s",path);
    if (raw.data[0]==0x30 && !dsa) return raw;
    buf_u8(&raw,0);
    if (dsa) {
        *dsa=strstr((char *)raw.data,"-----BEGIN DSA PRIVATE KEY-----")!=NULL;
        if (!*dsa && !strstr((char *)raw.data,"-----BEGIN RSA PRIVATE KEY-----"))
            ac_die("%s: expected an unencrypted DSA or RSA private key",path);
    }
    if (!CryptStringToBinaryA((char *)raw.data,0,CRYPT_STRING_BASE64HEADER,NULL,&len,NULL,NULL))
        ac_die("%s: invalid PEM",path);
    buf_zeros(&der,len);
    if (!CryptStringToBinaryA((char *)raw.data,0,CRYPT_STRING_BASE64HEADER,der.data,&len,NULL,NULL))
        ac_die("%s: cannot decode PEM",path);
    SecureZeroMemory(raw.data,raw.len);
    buf_free(&raw);
    return der;
}

static Bytes public_bits(PCCERT_CONTEXT ctx)
{
    CRYPT_BIT_BLOB bits=ctx->pCertInfo->SubjectPublicKeyInfo.PublicKey;
    Bytes b={bits.pbData,bits.cbData};
    if (bits.cUnusedBits) ac_die("invalid certificate public key");
    return b;
}

static void matching(Bytes *public_key, const BigNum *private_component)
{
    BigNum expected;
    integer(public_key,&expected);
    if (bn_cmp(&expected,private_component)) ac_die("certificate and private key do not match");
}

void sis_signature(Buf *controller, const char *certpath, const char *keypath)
{
    int is_dsa;
    Buf cert=decode(certpath,NULL), priv=decode(keypath,&is_dsa);
    Buf algorithm={0}, sig={0}, blob={0}, array={0}, chain={0}, certchain={0};
    Bytes input={priv.data,priv.len}, key=take(&input,0x30), pub;
    BigNum version;
    const char *oid;
    u8 hash[20];
    PCCERT_CONTEXT ctx=CertCreateCertificateContext(X509_ASN_ENCODING,cert.data,(DWORD)cert.len);
    if (!ctx || input.len) ac_die("invalid certificate or private key");
    integer(&key,&version);
    if (!bn_is_zero(&version)) ac_die("unsupported private key version");
    pub=public_bits(ctx);
    sha1(controller->data,controller->len,hash);
    if (is_dsa) {
        DsaKey d;
        Der rs, encoded;
        BigNum v;
        u8 r[20],s[20];
        CRYPT_OBJID_BLOB par=ctx->pCertInfo->SubjectPublicKeyInfo.Algorithm.Parameters;
        Bytes parameters={par.pbData,par.cbData}, params=take(&parameters,0x30);
        if (strcmp(ctx->pCertInfo->SubjectPublicKeyInfo.Algorithm.pszObjId,"1.2.840.10040.4.1"))
            ac_die("certificate does not contain a DSA key");
        integer(&key,&d.p); integer(&key,&d.q); integer(&key,&d.g); integer(&key,&d.y); integer(&key,&d.x);
        matching(&params,&d.p); matching(&params,&d.q); matching(&params,&d.g); matching(&pub,&d.y);
        if (bn_bits(&d.q)!=160 || bn_bits(&d.p)!=1024 || key.len) ac_die("expected 1024/160-bit DSA");
        bn_modpow(&v,&d.g,&d.x,&d.p);
        if (bn_cmp(&v,&d.y) || dsa_sign(&d,hash,r,s)) ac_die("invalid DSA private key");
        der_init(&rs); der_init(&encoded);
        bn_from_bytes(&v,r,sizeof(r)); der_int(&rs,&v);
        bn_from_bytes(&v,s,sizeof(s)); der_int(&rs,&v);
        der_tlv(&encoded,0x30,rs.data,rs.len); buf_put(&blob,encoded.data,encoded.len);
        der_free(&rs); der_free(&encoded); SecureZeroMemory(&d,sizeof(d));
        oid="1.2.840.10040.4.3";
    } else {
        RsaKey r;
        u8 bytes[AC_BN_LIMBS*4];
        size_t n=sizeof(bytes);
        Bytes nd=take(&pub,0x30);
        if (strcmp(ctx->pCertInfo->SubjectPublicKeyInfo.Algorithm.pszObjId,"1.2.840.113549.1.1.1"))
            ac_die("certificate does not contain an RSA key");
        integer(&key,&r.n); integer(&key,&r.e); integer(&key,&r.d); integer(&key,&r.p);
        integer(&key,&r.q); integer(&key,&r.dp); integer(&key,&r.dq); integer(&key,&r.qinv);
        matching(&nd,&r.n); matching(&nd,&r.e); r.bits=bn_bits(&r.n);
        if (key.len || rsa_sign_pkcs1(&r,0,hash,20,bytes,&n) || !rsa_verify_pkcs1(&r.n,&r.e,0,hash,20,bytes,n))
            ac_die("invalid RSA private key");
        buf_put(&blob,bytes,n); SecureZeroMemory(&r,sizeof(r)); oid="1.2.840.113549.1.1.5";
    }
    sis_string(&algorithm,oid); sis_field(&sig,38,&algorithm); sis_field(&sig,37,&blob);
    sis_element(&array,&sig); sis_array(&chain,36,&array);
    sis_field(&certchain,37,&cert); sis_field(&chain,22,&certchain);
    sis_field(controller,39,&chain);
    CertFreeCertificateContext(ctx); SecureZeroMemory(priv.data,priv.len); buf_free(&priv);
    buf_free(&cert); buf_free(&algorithm); buf_free(&sig); buf_free(&blob);
    buf_free(&array); buf_free(&chain); buf_free(&certchain);
}
