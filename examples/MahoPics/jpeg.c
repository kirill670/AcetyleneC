#include "picture.h"
#include <string.h>

typedef unsigned char Byte;
typedef struct { int first[17], base[17], count[17]; Byte value[256]; int valid; } Huff;
typedef struct {
    int id, h, v, quant, dc, ac, predictor, stride, rows, used_w, used_h;
    short *coeff;
    signed char shift[64];
    Byte sample_x[32], pixels[32 * 32];
} Component;
typedef struct {
    const Byte *pos, *end;
    int bits, buffer, marker, error, width, height, count, hmax, vmax, cols, rows;
    int restart, orientation, adobe, progressive, planes, eob, scans;
    int scan_count, order[3], lo, hi, ah, al, block_size;
    int strip_width;
    unsigned *strip;
    unsigned long long *sums;
    Huff tables[2][4];
    int quant[4][64];
    Component c[3];
    PixelTarget *target;
} Jpeg;

static const Byte zig[64] = {
     0, 1, 8,16, 9, 2, 3,10,17,24,32,25,18,11, 4, 5,
    12,19,26,33,40,48,41,34,27,20,13, 6, 7,14,21,28,
    35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,
    58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63
};
static const short basis8[64] = {
    181,251,237,213,181,142, 98, 50, 181,213, 98,-50,-181,-251,-237,-142,
    181,142,-98,-251,-181,50,237,213, 181,50,-237,-142,181,213,-98,-251,
    181,-50,-237,142,181,-213,-98,251, 181,-142,-98,251,-181,-50,237,-213,
    181,-213,98,50,-181,251,-237,142, 181,-251,237,-213,181,-142,98,-50
};
static const short basis4[32] = {
    181,232,167,81,0,-54,-69,-46, 181,96,-167,-197,0,131,69,-19,
    181,-96,-167,197,0,-131,69,19, 181,-232,167,-81,0,54,-69,46
};
static const short basis2[16] = {181,164,0,-58,0,38,0,-33, 181,-164,0,58,0,-38,0,33};

static int clip(int n) { return n < 0 ? 0 : (n > 255 ? 255 : n); }
static int be16(const Byte *p) { return p[0] * 256 + p[1]; }
static int ex16(const Byte *p, int le) { return le ? p[0] + p[1] * 256 : be16(p); }
static unsigned ex32(const Byte *p, int le)
{
    return le ? ex16(p, 1) | (unsigned)ex16(p + 2, 1) << 16 : (unsigned)be16(p) << 16 | be16(p + 2);
}

static int orientation(const Byte *p, int n)
{
    unsigned offset;
    int count, le;
    if (n < 14 || memcmp(p, "Exif\0\0", 6)) return 1;
    p += 6;
    n -= 6;
    le = p[0] == 'I' && p[1] == 'I';
    if ((!le && (p[0] != 'M' || p[1] != 'M')) || ex16(p + 2, le) != 42) return 1;
    offset = ex32(p + 4, le);
    if (offset > (unsigned)n - 2) return 1;
    count = ex16(p + offset, le);
    if (count > (n - (int)offset - 2) / 12) return 1;
    for (p += offset + 2; count--; p += 12) {
        if (ex16(p, le) == 274 && ex16(p + 2, le) == 3 && ex32(p + 4, le) == 1) {
            int v = ex16(p + 8, le);
            return v >= 1 && v <= 8 ? v : 1;
        }
    }
    return 1;
}

static int next_marker(Jpeg *j)
{
    int m = j->marker;
    j->marker = 0;
    j->bits = 0;
    if (m) return m;
    if (j->pos == j->end || *j->pos++ != 255) return 0;
    while (j->pos < j->end && *j->pos == 255) ++j->pos;
    return j->pos < j->end ? *j->pos++ : 0;
}

static int bit(Jpeg *j)
{
    if (!j->bits) {
        if (j->pos == j->end || j->marker) { j->error = PicInvalid; return 0; }
        j->buffer = *j->pos++;
        if (j->buffer == 255) {
            while (j->pos < j->end && *j->pos == 255) ++j->pos;
            if (j->pos == j->end) { j->error = PicInvalid; return 0; }
            j->marker = *j->pos++;
            if (j->marker) { j->error = PicInvalid; return 0; }
        }
        j->bits = 8;
    }
    return (j->buffer >> --j->bits) & 1;
}

static int bits(Jpeg *j, int n)
{
    int v = 0;
    while (n--) v = v * 2 + bit(j);
    return v;
}

static int extend(Jpeg *j, int n)
{
    int v;
    if (!n) return 0;
    v = bits(j, n);
    return v < (1 << (n - 1)) ? v + 1 - (1 << n) : v;
}

static int symbol(Jpeg *j, const Huff *h)
{
    int code = 0, len;
    for (len = 1; len <= 16; ++len) {
        int index;
        code = code * 2 + bit(j);
        index = code - h->first[len];
        if ((unsigned)index < (unsigned)h->count[len]) return h->value[h->base[len] + index];
    }
    j->error = PicInvalid;
    return 0;
}

static int huffman(Jpeg *j, const Byte *p, int n)
{
    while (n) {
        int i, tag, used = 0, code = 0;
        Huff *h;
        if (n < 17) return PicInvalid;
        tag = *p++;
        if (tag & ~0x13) return PicInvalid;
        h = &j->tables[tag >> 4][tag & 3];
        for (i = 1; i <= 16; ++i) {
            h->base[i] = used;
            h->first[i] = code;
            h->count[i] = *p++;
            used += h->count[i];
            code += h->count[i];
            if (code > (1 << i)) return PicInvalid;
            code *= 2;
        }
        if (!used || used > 256 || used > n - 17) return PicInvalid;
        memcpy(h->value, p, used);
        h->valid = 1;
        n -= 17 + used;
        p += used;
    }
    return PicOk;
}

static int quantization(Jpeg *j, const Byte *p, int n)
{
    while (n > 0) {
        int i, table = *p++;
        if (table > 3 || n < 65) return PicUnsupported;
        for (i = 0; i < 64; ++i) {
            if (!*p) return PicInvalid;
            j->quant[table][zig[i]] = *p++;
        }
        n -= 65;
    }
    return PicOk;
}

static int frame(Jpeg *j, const Byte *p, int n)
{
    int i, k, units = 0;
    if (j->count || n < 6 || p[0] != 8) return PicUnsupported;
    j->height = be16(p + 1);
    j->width = be16(p + 3);
    j->count = p[5];
    if (j->count != 1 && j->count != 3) return PicUnsupported;
    if (n != 6 + 3 * j->count || !j->width || !j->height) return PicInvalid;
    if ((unsigned)j->width > 64000000u / j->height) return PicTooLarge;
    for (i = 0, p += 6; i < j->count; ++i, p += 3) {
        Component *c = &j->c[i];
        c->id = p[0]; c->h = p[1] >> 4; c->v = p[1] & 15; c->quant = p[2];
        if (!c->h || !c->v || c->h > 4 || c->v > 4 || c->quant > 3) return PicInvalid;
        if (j->count == 1) c->h = c->v = 1;
        for (k = 0; k < i; ++k) if (j->c[k].id == c->id) return PicInvalid;
        if (c->h > j->hmax) j->hmax = c->h;
        if (c->v > j->vmax) j->vmax = c->v;
        units += c->h * c->v;
        memset(c->shift, -1, sizeof(c->shift));
    }
    if (units > 10) return PicInvalid;
    j->cols = (j->width + j->hmax * 8 - 1) / (j->hmax * 8);
    j->rows = (j->height + j->vmax * 8 - 1) / (j->vmax * 8);
    for (i = 0; i < j->count; ++i) {
        Component *c = &j->c[i];
        c->stride = j->cols * c->h; c->rows = j->rows * c->v;
        c->used_w = (j->width * c->h + j->hmax * 8 - 1) / (j->hmax * 8);
        c->used_h = (j->height * c->v + j->vmax * 8 - 1) / (j->vmax * 8);
    }
    return PicOk;
}

static int coefficient(Jpeg *j, short *slot, int value)
{
    if (value < -2048 || value > 2047) { j->error = PicInvalid; return 0; }
    *slot = (short)value;
    return 1;
}

static void refine(Jpeg *j, short *slot, int step)
{
    int v = *slot;
    if (bit(j) && !(v & step)) coefficient(j, slot, v < 0 ? v - step : v + step);
}

static void read_block(Jpeg *j, Component *c, short *b)
{
    int k = j->lo, step = 1 << j->al;
    if (!k) {
        if (j->ah) {
            if (bit(j)) coefficient(j, b, b[0] | step);
        } else {
            int n = symbol(j, &j->tables[0][c->dc]);
            if (n > 11) { j->error = PicInvalid; return; }
            c->predictor += extend(j, n);
            if (c->predictor < -2048 || c->predictor > 2047 ||
                !coefficient(j, b, c->predictor * step)) { j->error = PicInvalid; return; }
        }
        k = 1;
    }
    if (k > j->hi || j->error) return;
    if (!j->eob) {
        while (k <= j->hi && !j->error) {
            int s = symbol(j, &j->tables[1][c->ac]);
            int run = s >> 4, n = s & 15, value = 0;
            if (n) {
                if (n > 10 || (j->ah && n != 1)) { j->error = PicInvalid; return; }
                value = extend(j, n) * step;
            } else if (run != 15) {
                if (!j->progressive && run) { j->error = PicInvalid; return; }
                j->eob = (1 << run) + bits(j, run);
                break;
            } else {
                run = 16;
            }
            while (k <= j->hi) {
                short *slot = b + zig[k];
                if (*slot && j->ah) refine(j, slot, step);
                else if (run) --run;
                else break;
                ++k;
                if (!n && !run) break;
            }
            if (run || (n && k > j->hi)) { j->error = PicInvalid; return; }
            if (n && !coefficient(j, b + zig[k++], value)) return;
        }
    }
    if (j->eob) {
        if (j->ah) for (; k <= j->hi; ++k) if (b[zig[k]]) refine(j, b + zig[k], step);
        --j->eob;
    }
}

static void idct(Jpeg *j, Component *c, int bx, int by, const short *b)
{
    int n = j->block_size, stride = n * c->h, x, y, u, v, any = 0;
    int a[64];
    const short *basis = n == 8 ? basis8 : (n == 4 ? basis4 : basis2);
    const int *q = j->quant[c->quant];
    Byte *dest = c->pixels + by * n * stride + bx * n;
    if (n > 1) for (u = 1; u < 64; ++u) any |= b[u];
    if (!any) {
        int gray = clip(128 + ((b[0] * q[0] + 4) >> 3));
        for (y = 0; y < n; ++y) memset(dest + y * stride, gray, n);
        return;
    }
    for (v = 0; v < 8; ++v) {
        for (x = 0; x < n; ++x) {
            int sum = 0;
            for (u = 0; u < 8; ++u) sum += b[v * 8 + u] * q[v * 8 + u] * basis[x * 8 + u];
            a[v * n + x] = (sum + 256) >> 9;
        }
    }
    for (y = 0; y < n; ++y) for (x = 0; x < n; ++x) {
        int sum = 0;
        for (v = 0; v < 8; ++v) sum += a[v * n + x] * basis[y * 8 + v];
        dest[y * stride + x] = clip(128 + ((sum + 256) >> 9));
    }
}

static int box_edge(int index, int size, int count)
{
    return (index * size + count / 2) / count;
}

static void filter_strip(Jpeg *j, int first_y, int rows)
{
    PixelTarget *t = j->target;
    int step = 8 / j->block_size, y, x;
    int out_y = first_y * step * t->height / j->height;
    while (out_y && box_edge(out_y, j->height, t->height) > first_y * step) --out_y;
    while (box_edge(out_y + 1, j->height, t->height) <= first_y * step) ++out_y;
    for (y = 0; y < rows; ++y) {
        const unsigned *row = j->strip + y * j->strip_width;
        int top = (first_y + y) * step, bottom = top + step;
        if (bottom > j->height) bottom = j->height;
        while (top < bottom) {
            int end = box_edge(out_y + 1, j->height, t->height);
            int next_y = bottom < end ? bottom : end;
            int left = 0;
            for (x = 0; x < t->width; ++x) {
                int right = box_edge(x + 1, j->width, t->width);
                int sx = left / step, pos = left;
                unsigned r = 0, g = 0, b = 0;
                unsigned long long *sum = j->sums + 3 * x;
                while (pos < right) {
                    unsigned rgb = row[sx++];
                    int next = sx * step;
                    if (next > right) next = right;
                    r += (rgb >> 16) * (next - pos);
                    g += ((rgb >> 8) & 255) * (next - pos);
                    b += (rgb & 255) * (next - pos);
                    pos = next;
                }
                sum[0] += r * (next_y - top);
                sum[1] += g * (next_y - top);
                sum[2] += b * (next_y - top);
                if (next_y == end) {
                    unsigned area = (right - left) * (end - box_edge(out_y, j->height, t->height));
                    r = (sum[0] + area / 2) / area;
                    g = (sum[1] + area / 2) / area;
                    b = (sum[2] + area / 2) / area;
                    picture_pixel(t, x, out_y, r << 16 | g << 8 | b);
                    sum[0] = sum[1] = sum[2] = 0;
                }
                left = right;
            }
            if (next_y == end) ++out_y;
            top = next_y;
        }
    }
}

static void render_mcu(Jpeg *j, int mx, int my)
{
    PixelTarget *t = j->target;
    int n = j->block_size, w = j->hmax * n, h = j->vmax * n, step = 8 / n;
    int left = mx * w, top = my * h;
    int width = (j->width + step - 1) / step - left;
    int height = (j->height + step - 1) / step - top;
    int x, y, i, rgb_image = j->adobe == 0 ||
        (j->c[0].id == 'R' && j->c[1].id == 'G' && j->c[2].id == 'B');
    if (width > w) width = w;
    if (height > h) height = h;
    for (y = 0; y < height; ++y) {
        const Byte *row[3];
        for (i = 0; i < j->count; ++i) {
            Component *c = &j->c[i];
            row[i] = c->pixels + (y * c->v / j->vmax) * c->h * n;
        }
        for (x = 0; x < width; ++x) {
            int r, g, b;
            unsigned rgb;
            r = g = b = row[0][j->c[0].sample_x[x]];
            if (j->count == 3) {
                int c1 = row[1][j->c[1].sample_x[x]], c2 = row[2][j->c[2].sample_x[x]];
                if (rgb_image) { g = c1; b = c2; }
                else {
                    int cb = c1 - 128, cr = c2 - 128;
                    r = clip(r + ((359 * cr + 128) >> 8));
                    g = clip(g - ((88 * cb + 183 * cr + 128) >> 8));
                    b = clip(b + ((454 * cb + 128) >> 8));
                }
            }
            rgb = (unsigned)(r << 16 | g << 8 | b);
            if (j->strip) j->strip[y * j->strip_width + left + x] = rgb;
            else picture_pixel(t, left + x, top + y, rgb);
        }
    }
    if (j->strip && mx + 1 == j->cols) filter_strip(j, top, height);
}

static int start_scan(Jpeg *j, const Byte *p, int n)
{
    int i, k, mask = 0, bytes = 0;
    if (!j->count || n < 4 || ++j->scans > 128) return PicInvalid;
    j->scan_count = *p++;
    if (j->scan_count < 1 || j->scan_count > j->count || n != 4 + 2 * j->scan_count) return PicInvalid;
    for (i = 0; i < j->scan_count; ++i, p += 2) {
        Component *c;
        for (k = 0; k < j->count && j->c[k].id != p[0]; ++k) {}
        if (k == j->count || (mask & (1 << k)) || (p[1] & ~0x33)) return PicInvalid;
        mask |= 1 << k;
        j->order[i] = k;
        c = &j->c[k];
        c->dc = p[1] >> 4; c->ac = p[1] & 15;
        if (!j->quant[c->quant][0]) return PicInvalid;
    }
    j->lo = p[0]; j->hi = p[1]; j->ah = p[2] >> 4; j->al = p[2] & 15;
    if (j->hi > 63 || j->lo > j->hi || j->al > 13 ||
        (j->ah && j->ah != j->al + 1)) return PicInvalid;
    if (j->progressive) {
        if ((!j->lo && j->hi) || (j->lo && j->scan_count != 1)) return PicInvalid;
    } else if (j->lo || j->hi != 63 || p[2]) return PicInvalid;
    for (i = 0; i < j->scan_count; ++i) {
        Component *c = &j->c[j->order[i]];
        if ((!j->lo && !j->ah && !j->tables[0][c->dc].valid) ||
            (j->hi && !j->tables[1][c->ac].valid)) return PicInvalid;
        for (k = j->lo; k <= j->hi; ++k) {
            if (c->shift[k] != (j->ah ? j->ah : -1)) return PicInvalid;
            c->shift[k] = (signed char)j->al;
        }
        c->predictor = 0;
    }
    j->eob = j->bits = 0;
    if (j->scans != 1) return PicOk;
    i = picture_begin(j->target, j->width, j->height, j->orientation);
    if (i) return i;
    j->block_size = 8;
    while (j->block_size > 1 && j->target->width * 16 <= j->width * j->block_size &&
           j->target->height * 16 <= j->height * j->block_size) j->block_size /= 2;
    for (i = 0; i < j->count; ++i) {
        Component *c = &j->c[i];
        for (k = 0; k < j->hmax * j->block_size; ++k)
            c->sample_x[k] = (Byte)(k * c->h / j->hmax);
    }
    if (j->target->width != j->width || j->target->height != j->height) {
        int step = 8 / j->block_size;
        j->strip_width = (j->width + step - 1) / step;
        j->strip = pic_alloc(j->strip_width * j->vmax * j->block_size * sizeof(*j->strip));
        j->sums = pic_alloc(3 * j->target->width * sizeof(*j->sums));
        if (!j->strip || !j->sums) return PicMemory;
        memset(j->sums, 0, 3 * j->target->width * sizeof(*j->sums));
    }
    j->planes = j->progressive || j->scan_count != j->count;
    if (j->planes) for (i = 0; i < j->count; ++i) {
        Component *c = &j->c[i];
        int blocks = c->stride * c->rows;
        if (blocks > (20 * 1024 * 1024 - bytes) / 128) return PicTooLarge;
        bytes += blocks * 128;
        c->coeff = pic_alloc(blocks * 128);
        if (!c->coeff) return PicMemory;
        memset(c->coeff, 0, blocks * 128);
    }
    return PicOk;
}

static int scan(Jpeg *j)
{
    int single = j->scan_count == 1, mx, my, i, bx, by, mcu = 0, rst = 0;
    Component *first = &j->c[j->order[0]];
    int cols = single ? first->used_w : j->cols;
    int rows = single ? first->used_h : j->rows;
    short scratch[64];
    for (my = 0; my < rows; ++my) for (mx = 0; mx < cols; ++mx, ++mcu) {
        if (*j->target->cancel) return PicCancelled;
        if (j->restart && mcu && mcu % j->restart == 0) {
            if (j->eob || next_marker(j) != 0xd0 + rst) return PicInvalid;
            rst = (rst + 1) & 7;
            for (i = 0; i < j->count; ++i) j->c[i].predictor = 0;
        }
        for (i = 0; i < j->scan_count; ++i) {
            Component *c = &j->c[j->order[i]];
            int h = single ? 1 : c->h, v = single ? 1 : c->v;
            for (by = 0; by < v; ++by) for (bx = 0; bx < h; ++bx) {
                short *block = scratch;
                if (j->planes) block = c->coeff + ((my * v + by) * c->stride + mx * h + bx) * 64;
                else memset(scratch, 0, sizeof(scratch));
                read_block(j, c, block);
                if (j->error) return j->error;
                if (!j->planes) idct(j, c, bx, by, block);
            }
        }
        if (!j->planes) render_mcu(j, mx, my);
    }
    return j->eob ? PicInvalid : PicOk;
}

static int finish(Jpeg *j)
{
    int mx, my, i, x, y;
    if (!j->scans) return PicInvalid;
    for (i = 0; i < j->count; ++i) if (j->c[i].shift[0] < 0) return PicInvalid;
    if (j->planes) for (my = 0; my < j->rows; ++my) for (mx = 0; mx < j->cols; ++mx) {
        if (*j->target->cancel) return PicCancelled;
        for (i = 0; i < j->count; ++i) {
            Component *c = &j->c[i];
            for (y = 0; y < c->v; ++y) for (x = 0; x < c->h; ++x)
                idct(j, c, x, y, c->coeff + ((my * c->v + y) * c->stride + mx * c->h + x) * 64);
        }
        render_mcu(j, mx, my);
    }
    return PicOk;
}

int jpeg_decode(PixelTarget *target, const Byte *data, int size)
{
    Jpeg *j = pic_alloc(sizeof(*j));
    int result = PicInvalid, i;
    if (!j) return PicMemory;
    memset(j, 0, sizeof(*j));
    j->target = target; j->orientation = 1; j->adobe = -1;
    j->pos = data + 2; j->end = data + size;
    for (;;) {
        int n, m = next_marker(j);
        const Byte *p;
        if (*target->cancel) { result = PicCancelled; break; }
        if (m == 0xd9) { result = finish(j); break; }
        if (!m || m == 0xd8 || (m >= 0xd0 && m <= 0xd7) || j->end - j->pos < 2) { result = PicInvalid; break; }
        n = be16(j->pos);
        if (n < 2 || j->end - j->pos < n) { result = PicInvalid; break; }
        p = j->pos + 2; j->pos += n; n -= 2;
        result = PicOk;
        if (m == 0xc0 || m == 0xc1 || m == 0xc2) { j->progressive = m == 0xc2; result = frame(j, p, n); }
        else if (m == 0xc4) result = huffman(j, p, n);
        else if (m == 0xdb) result = quantization(j, p, n);
        else if (m == 0xdd) { if (n != 2) result = PicInvalid; else j->restart = be16(p); }
        else if (m == 0xe1 && !j->scans && n >= 6 && !memcmp(p, "Exif\0\0", 6)) j->orientation = orientation(p, n);
        else if (m == 0xee && !j->scans && n >= 12 && !memcmp(p, "Adobe", 5)) j->adobe = p[11];
        else if (m == 0xda) { result = start_scan(j, p, n); if (!result) result = scan(j); }
        else if (m < 0xe0 || (m > 0xef && m != 0xfe)) result = PicUnsupported;
        if (result) break;
    }
    for (i = 0; i < 3; ++i) if (j->c[i].coeff) pic_free(j->c[i].coeff);
    if (j->sums) pic_free(j->sums);
    if (j->strip) pic_free(j->strip);
    pic_free(j);
    return result;
}
