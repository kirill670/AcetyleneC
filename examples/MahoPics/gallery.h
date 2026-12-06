#ifndef MAHOPICS_GALLERY_H
#define MAHOPICS_GALLERY_H

#include <acetylene/s60gui.h>
#include "picture.h"

enum { JobNone, JobScan, JobThumb, JobView, CacheSize = 18 };
enum { MenuOpen, MenuZoom, MenuChrome, MenuPlay, MenuRefresh, MenuExit };

typedef struct {
    long long modified;
    int length, name, demo;
    unsigned short path[1];
} Photo;

typedef struct {
    Photo **photos;
    int count, capacity, unreadable;
} Library;

typedef struct {
    int kind, index, width, height, path_length, result, os_error;
    volatile int cancel;
    unsigned short path[256];
    Library library;
    Picture picture;
} Job;

typedef struct {
    AcBitmap image;
    int index, width, height, error;
    unsigned stamp;
} Thumbnail;

typedef struct {
    int width, height, margin, gap, top, tile_w, tile_h, caption, footer, columns, rows, unit;
} Layout;

typedef struct {
    AcWs ws;
    AcScreen screen;
    AcWsNode group;
    AcWindow window;
    void *gc, *fonts[3];
    int font_px[3];
    AcHandle thread, timer;
    AcStatus event_status, redraw_status, job_status, timer_status;
    Job job;
    Library library;
    Thumbnail cache[CacheSize];
    AcBitmap image;
    Layout layout;
    int selected, first, viewer, zoom, pan_x, pan_y, hidden, play, timer_armed;
    int scan_needed, scan_error, menu, menu_row, quit, image_index, image_error, image_os_error;
    int image_w, image_h, original_w, original_h;
    unsigned use;
} Gallery;

void library_free(Library *library);
int library_scan(Job *job, AcHandle *fs);
int gallery_worker(void *arg);
void gallery_layout(Gallery *g, int width, int height);
void gallery_reveal(Gallery *g);
int gallery_menu(const Gallery *g, int *items);
void gallery_key(Gallery *g, int key);
void gallery_tap(Gallery *g, int x, int y);
void gallery_step(Gallery *g, int delta);
void gallery_draw(Gallery *g);
void gallery_schedule(Gallery *g);
void gallery_finished(Gallery *g);
void gallery_timer(Gallery *g);
const char *gallery_problem(int error, int os_error);
const char *gallery_action(int action, const Gallery *g);
#endif
