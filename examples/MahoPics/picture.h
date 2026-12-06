#ifndef MAHOPICS_PICTURE_H
#define MAHOPICS_PICTURE_H

enum { PicOk, PicInvalid, PicUnsupported, PicMemory, PicCancelled, PicTooLarge, PicUnavailable };
typedef struct {
    unsigned *pixels;
    int width, height, original_width, original_height;
} Picture;
typedef struct {
    Picture *image;
    int max_width, max_height, width, height, orientation;
    volatile int *cancel;
} PixelTarget;

void *pic_alloc(int bytes);
void pic_free(void *memory);
int picture_begin(PixelTarget *target, int width, int height, int orientation);
void picture_pixel(PixelTarget *target, int x, int y, unsigned rgb);
int picture_decode(Picture *picture, const unsigned char *data, int size, int width, int height, volatile int *cancel);
int jpeg_decode(PixelTarget *target, const unsigned char *data, int size);
int png_decode(PixelTarget *target, const unsigned char *data, int size);
#endif
