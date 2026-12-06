#include "picture.h"
#include <string.h>

typedef unsigned char Byte;
typedef struct {
    const Byte *next_in;
    unsigned avail_in;
    unsigned long total_in;
    Byte *next_out;
    unsigned avail_out;
    unsigned long total_out;
    char *message;
    void *state;
    void *(*alloc)(void *, unsigned, unsigned);
    void (*release)(void *, void *);
    void *opaque;
    int data_type;
    unsigned long adler, reserved;
} ZStream;

extern int inflateInit_(ZStream *, const char *, int);
extern int inflate(ZStream *, int);
extern int inflateEnd(ZStream *);
extern unsigned long crc32(unsigned long, const Byte *, unsigned);

typedef struct {
    const Byte *chunks, *end, *palette, *alpha;
    int colors, alpha_size, width, height, depth, channels, type, interlaced, ended;
    ZStream z;
} Png;

static unsigned word(const Byte *p)
{
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | p[2] << 8 | p[3];
}

static void *zalloc(void *opaque, unsigned count, unsigned size)
{
    (void)opaque;
    if (!size || count > 0x7fffffffu / size) return 0;
    return pic_alloc(count * size);
}

static void zfree(void *opaque, void *memory)
{
    (void)opaque;
    pic_free(memory);
}

static int header(Png *p, const Byte *data, int size)
{
    const Byte *next = data + 8;
    int seen = 0, after_idat = 0;
    if (size < 33 || memcmp(data, "\211PNG\r\n\032\n", 8)) return PicInvalid;
    p->end = data + size;
    while (p->end - next >= 12) {
        const Byte *tag = next + 4, *v = next + 8;
        unsigned n = word(next);
        if (n > (unsigned)(p->end - next) - 12) return PicInvalid;
        if ((unsigned)crc32(0, tag, n + 4) != word(v + n)) return PicInvalid;
        if (!seen && memcmp(tag, "IHDR", 4)) return PicInvalid;
        if (!memcmp(tag, "IHDR", 4)) {
            if (seen || n != 13) return PicInvalid;
            p->width = (int)word(v); p->height = (int)word(v + 4);
            p->depth = v[8]; p->type = v[9]; p->interlaced = v[12];
            if (p->width < 1 || p->height < 1 || p->width > 65535 || p->height > 65535 ||
                (unsigned)p->width > 48000000u / p->height) return PicTooLarge;
            if (v[10] || v[11] || p->interlaced > 1) return PicUnsupported;
            switch (p->type) {
            case 0: p->channels = 1; break;
            case 2: p->channels = 3; break;
            case 3: p->channels = 1; break;
            case 4: p->channels = 2; break;
            case 6: p->channels = 4; break;
            default: return PicUnsupported;
            }
            if (p->depth != 8 && p->depth != 16 &&
                ((p->type != 0 && p->type != 3) || (p->depth != 1 && p->depth != 2 && p->depth != 4)))
                return PicInvalid;
            if (p->type == 3 && p->depth == 16) return PicInvalid;
            seen = 1;
        } else if (!memcmp(tag, "PLTE", 4)) {
            if (p->chunks || p->palette || !n || n % 3 || n > 768 ||
                p->type == 0 || p->type == 4 || (p->type == 3 && n / 3 > (1u << p->depth))) return PicInvalid;
            p->palette = v; p->colors = n / 3;
        } else if (!memcmp(tag, "tRNS", 4)) {
            if (p->chunks || p->alpha || (p->type == 0 && n != 2) ||
                (p->type == 2 && n != 6) || (p->type == 3 && (!n || n > (unsigned)p->colors)) ||
                p->type == 4 || p->type == 6) return PicInvalid;
            p->alpha = v; p->alpha_size = n;
        } else if (!memcmp(tag, "IDAT", 4)) {
            if (after_idat || (p->type == 3 && !p->palette)) return PicInvalid;
            if (!p->chunks) p->chunks = next;
        } else if (!memcmp(tag, "IEND", 4)) {
            return n || !p->chunks || next + 12 != p->end ? PicInvalid : PicOk;
        } else {
            if (!(tag[0] & 32)) return PicUnsupported;
            if (p->chunks) after_idat = 1;
        }
        next += n + 12;
    }
    return PicInvalid;
}

static int feed(Png *p, Byte *output, unsigned count)
{
    p->z.next_out = output; p->z.avail_out = count;
    while (p->z.avail_out) {
        unsigned before_in, before_out;
        int result;
        if (p->ended) return PicInvalid;
        while (!p->z.avail_in && p->end - p->chunks >= 12 && !memcmp(p->chunks + 4, "IDAT", 4)) {
            p->z.avail_in = word(p->chunks);
            p->z.next_in = p->chunks + 8;
            p->chunks += p->z.avail_in + 12;
        }
        before_in = p->z.avail_in; before_out = p->z.avail_out;
        result = inflate(&p->z, 0);
        if (result == 1) { p->ended = 1; break; }
        if (result == -4) return PicMemory;
        if (result || (before_in == p->z.avail_in && before_out == p->z.avail_out)) return PicInvalid;
    }
    return PicOk;
}

static int distance(int v) { return v < 0 ? -v : v; }

static int unfilter(Byte *row, const Byte *previous, int size, int bpp)
{
    int i, kind = *row++;
    if (kind > 4) return PicInvalid;
    if (!kind) return PicOk;
    for (i = 0; i < size; ++i) {
        int a = i >= bpp ? row[i - bpp] : 0, b = previous[i], c, pa, pb, pc;
        switch (kind) {
        case 1: row[i] += a; break;
        case 2: row[i] += b; break;
        case 3: row[i] += (a + b) / 2; break;
        case 4:
            c = i >= bpp ? previous[i - bpp] : 0;
            pa = distance(b - c); pb = distance(a - c); pc = distance(a + b - c - c);
            row[i] += pa <= pb && pa <= pc ? a : (pb <= pc ? b : c);
            break;
        }
    }
    return PicOk;
}

static int sample(const Byte *row, int i, int d)
{
    if (d == 8) return row[i];
    if (d == 16) return row[i * 2] * 256 + row[i * 2 + 1];
    return (row[(i * d) >> 3] >> (8 - d - ((i * d) & 7))) & ((1 << d) - 1);
}

static int color(const Png *p, const Byte *row, int x, unsigned *rgb)
{
    int r, g, b, a = 255, max = (1 << p->depth) - 1;
    int i = x * p->channels;
    r = g = b = sample(row, i, p->depth);
    if (p->type == 3) {
        int index = r;
        if (index >= p->colors) return PicInvalid;
        r = p->palette[index * 3]; g = p->palette[index * 3 + 1]; b = p->palette[index * 3 + 2];
        if (index < p->alpha_size) a = p->alpha[index];
    } else {
        const Byte *tr = p->alpha;
        if (p->type == 2 || p->type == 6) { g = sample(row, i + 1, p->depth); b = sample(row, i + 2, p->depth); }
        if (p->type == 4 || p->type == 6) a = sample(row, i + p->channels - 1, p->depth) * 255 / max;
        else if (tr && r == tr[0] * 256 + tr[1] && (p->type == 0 ||
                 (g == tr[2] * 256 + tr[3] && b == tr[4] * 256 + tr[5]))) a = 0;
        if (p->depth != 8) { r = r * 255 / max; g = g * 255 / max; b = b * 255 / max; }
    }
    if (a != 255) {
        r = (r * a + 28 * (255 - a) + 127) / 255;
        g = (g * a + 30 * (255 - a) + 127) / 255;
        b = (b * a + 33 * (255 - a) + 127) / 255;
    }
    *rgb = r << 16 | g << 8 | b;
    return PicOk;
}

static int rows(Png *p, PixelTarget *t, Byte *both, int stride, int x0, int y0, int dx, int dy)
{
    int width = (p->width - x0 + dx - 1) / dx, y, error;
    int bpp = (p->channels * p->depth + 7) / 8;
    int bytes = (width * p->channels * p->depth + 7) / 8;
    Byte *row = both, *prev = both + stride;
    if (!width || y0 >= p->height) return PicOk;
    memset(prev + 1, 0, bytes);
    for (y = y0; y < p->height; y += dy) {
        int x, oy, source_y;
        Byte *swap;
        if (*t->cancel) return PicCancelled;
        error = feed(p, row, bytes + 1);
        if (error || p->z.avail_out) return error ? error : PicInvalid;
        error = unfilter(row, prev + 1, bytes, bpp);
        if (error) return error;
        oy = (y * t->height + p->height - 1) / p->height;
        source_y = oy * p->height / t->height;
        if (oy < t->height && source_y == y) for (x = 0; x < t->width; ++x) {
            int sx = x * p->width / t->width;
            if (sx >= x0 && (sx - x0) % dx == 0) {
                unsigned rgb;
                error = color(p, row + 1, (sx - x0) / dx, &rgb);
                if (error) return error;
                t->image->pixels[oy * t->width + x] = rgb;
            }
        }
        swap = row; row = prev; prev = swap;
    }
    return PicOk;
}

int png_decode(PixelTarget *t, const Byte *data, int size)
{
    static const Byte pass[7][4] = {{0,0,8,8},{4,0,8,8},{0,4,4,8},{2,0,4,4},{0,2,2,4},{1,0,2,2},{0,1,1,2}};
    Png p;
    Byte *buf, end_byte;
    int i, stride, result;
    memset(&p, 0, sizeof(p));
    result = header(&p, data, size);
    if (result) return result;
    result = picture_begin(t, p.width, p.height, 1);
    if (result) return result;
    stride = (p.width * p.depth * p.channels + 7) / 8 + 1;
    buf = pic_alloc(stride * 2);
    if (!buf) return PicMemory;
    p.z.alloc = zalloc; p.z.release = zfree;
    result = inflateInit_(&p.z, "1.1.3", sizeof(p.z));
    if (result) result = result == -4 ? PicMemory : PicInvalid;
    else {
        if (!p.interlaced) result = rows(&p, t, buf, stride, 0, 0, 1, 1);
        else for (i = 0; i < 7 && !result; ++i) result = rows(&p, t, buf, stride, pass[i][0], pass[i][1], pass[i][2], pass[i][3]);
        if (!result && !p.ended) {
            result = feed(&p, &end_byte, 1);
            if (!result && (!p.ended || p.z.avail_out != 1)) result = PicInvalid;
        }
        if (!result && p.z.avail_in) result = PicInvalid;
        inflateEnd(&p.z);
    }
    pic_free(buf);
    return result;
}
