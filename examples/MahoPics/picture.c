#include "picture.h"

static unsigned u16le(const unsigned char *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

static unsigned u32le(const unsigned char *p)
{
    return u16le(p) | u16le(p + 2) << 16;
}

int picture_begin(PixelTarget *t, int w, int h, int orientation)
{
    int max_w = t->max_width, max_h = t->max_height;
    Picture *p = t->image;
    if (w < 1 || h < 1 || w > 65535 || h > 65535) return PicTooLarge;
    if (orientation >= 5) { max_w = t->max_height; max_h = t->max_width; }
    t->width = w;
    t->height = h;
    if (w > max_w || h > max_h) {
        if (w * max_h > h * max_w) {
            t->width = max_w;
            t->height = (h * max_w + w / 2) / w;
        } else {
            t->height = max_h;
            t->width = (w * max_h + h / 2) / h;
        }
    }
    if (t->width < 1) t->width = 1;
    if (t->height < 1) t->height = 1;
    t->orientation = orientation;
    p->width = orientation >= 5 ? t->height : t->width;
    p->height = orientation >= 5 ? t->width : t->height;
    p->original_width = orientation >= 5 ? h : w;
    p->original_height = orientation >= 5 ? w : h;
    p->pixels = pic_alloc(p->width * p->height * sizeof(*p->pixels));
    return p->pixels ? PicOk : PicMemory;
}

void picture_pixel(PixelTarget *t, int x, int y, unsigned rgb)
{
    int dest_x = x, dest_y = y;
    if (t->orientation == 2 || t->orientation == 3 || t->orientation == 7 || t->orientation == 8)
        dest_x = t->width - x - 1;
    if (t->orientation == 3 || t->orientation == 4 || t->orientation == 6 || t->orientation == 7)
        dest_y = t->height - y - 1;
    if (t->orientation >= 5)
        t->image->pixels[dest_x * t->height + dest_y] = rgb;
    else
        t->image->pixels[dest_y * t->width + dest_x] = rgb;
}

static int bmp_decode(PixelTarget *t, const unsigned char *data, int size)
{
    int w, h, top_down, stride, bytes, x, y, error;
    unsigned offset, dib;
    if (size < 54) return PicInvalid;
    offset = u32le(data + 10);
    dib = u32le(data + 14);
    if (dib < 40 || dib > (unsigned)size - 14 || offset < dib + 14 || offset > (unsigned)size)
        return PicInvalid;
    w = (int)u32le(data + 18);
    h = (int)u32le(data + 22);
    if (w <= 0 || w > 65535 || h == 0 || h < -65535 || h > 65535) return PicTooLarge;
    if (u16le(data + 26) != 1) return PicInvalid;
    if (u32le(data + 30) || (u16le(data + 28) != 24 && u16le(data + 28) != 32)) return PicUnsupported;
    top_down = h < 0;
    if (top_down) h = -h;
    bytes = u16le(data + 28) / 8;
    stride = (w * bytes + 3) & ~3;
    if ((unsigned)h > ((unsigned)size - offset) / stride) return PicInvalid;
    error = picture_begin(t, w, h, 1);
    if (error) return error;
    for (y = 0; y < t->height; ++y) {
        int row = ((2 * y + 1) * h) / (2 * t->height);
        const unsigned char *p = data + offset + (top_down ? row : h - 1 - row) * stride;
        if (*t->cancel) return PicCancelled;
        for (x = 0; x < t->width; ++x) {
            const unsigned char *s = p + (((2 * x + 1) * w) / (2 * t->width)) * bytes;
            t->image->pixels[y * t->width + x] = s[2] << 16 | s[1] << 8 | s[0];
        }
    }
    return PicOk;
}

int picture_decode(Picture *picture, const unsigned char *data, int size, int width, int height, volatile int *cancel)
{
    PixelTarget target;
    int error;
    if (!picture || !data || !cancel || size < 2) return PicInvalid;
    if (width <= 0 || height <= 0 || width > 2048 || height > 2048) return PicTooLarge;
    target.image = picture;
    target.max_width = width;
    target.max_height = height;
    target.cancel = cancel;
    picture->pixels = 0;
    if (*cancel) return PicCancelled;
    if (data[0] == 0xff && data[1] == 0xd8) error = jpeg_decode(&target, data, size);
    else if (data[0] == 137 && data[1] == 'P') error = png_decode(&target, data, size);
    else if (data[0] == 'B' && data[1] == 'M') error = bmp_decode(&target, data, size);
    else error = PicUnsupported;
    if (error && picture->pixels) {
        pic_free(picture->pixels);
        picture->pixels = 0;
    }
    return error;
}
