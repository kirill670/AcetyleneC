#include "gallery.h"
#include <string.h>

static int upload(AcBitmap *bitmap, const Picture *p)
{
    AcSize size;
    AcBytes row;
    int y, error;
    size.w = p->width;
    size.h = p->height;
    ac_bitmap_reset(bitmap);
    error = ac_bitmap_create(bitmap, &size, AcColor16MU);
    if (error) return error == -4 ? PicMemory : PicUnavailable;
    for (y = 0; y < p->height; ++y) {
        ac_bytes(&row, (unsigned char *)(p->pixels + y * p->width), p->width * 4, p->width * 4);
        ac_bitmap_row(bitmap, &row, y);
    }
    return PicOk;
}

static Thumbnail *slot_for(Gallery *g, int index, int allocate)
{
    Thumbnail *oldest = &g->cache[0];
    int i;
    for (i = 0; i < CacheSize; ++i) {
        Thumbnail *t = &g->cache[i];
        if (t->index == index) return t;
        if (t->index < 0 || (oldest->index >= 0 && t->stamp < oldest->stamp)) oldest = t;
    }
    return allocate ? oldest : 0;
}

static void replace_library(Gallery *g)
{
    Job *j = &g->job;
    int i, selected = 0;
    Photo *old = g->library.count ? g->library.photos[g->selected] : 0;
    if (old) for (i = 0; i < j->library.count; ++i) {
        Photo *p = j->library.photos[i];
        if (p->length == old->length && !memcmp(old->path, p->path, p->length * sizeof(*p->path))) {
            selected = i;
            break;
        }
    }
    library_free(&g->library);
    g->library = j->library;
    memset(&j->library, 0, sizeof(j->library));
    g->selected = selected;
    g->first = 0;
    if (!g->library.count) g->viewer = g->zoom = g->hidden = g->play = 0;
    if (g->menu) {
        int items[6], count = gallery_menu(g, items);
        if (g->menu_row >= count) g->menu_row = count - 1;
    }
    g->image_index = -1;
    ac_bitmap_reset(&g->image);
    for (i = 0; i < CacheSize; ++i) {
        ac_bitmap_reset(&g->cache[i].image);
        g->cache[i].index = -1;
    }
    gallery_reveal(g);
}

void gallery_finished(Gallery *g)
{
    Job *j = &g->job;
    if (g->thread.handle) {
        if (ac_thread_exit_type(&g->thread) != 0 || g->job_status.value != 0) j->result = PicUnavailable;
        ac_close(&g->thread);
    }
    if (!j->cancel && !g->quit) {
        if (j->kind == JobScan) {
            g->scan_error = j->result ? j->result : 0;
            if (!j->result) replace_library(g);
        } else if (j->kind == JobView && g->viewer && j->index == g->selected) {
            g->image_index = j->index;
            g->image_error = j->result;
            g->image_os_error = j->os_error;
            if (!j->result) {
                g->image_error = upload(&g->image, &j->picture);
                g->image_w = j->picture.width;
                g->image_h = j->picture.height;
                g->original_w = j->picture.original_width;
                g->original_h = j->picture.original_height;
            } else ac_bitmap_reset(&g->image);
        } else if (j->kind == JobThumb) {
            Thumbnail *t = slot_for(g, j->index, 1);
            t->index = j->index;
            t->stamp = ++g->use;
            t->error = j->result;
            if (!j->result) {
                t->error = upload(&t->image, &j->picture);
                t->width = j->picture.width;
                t->height = j->picture.height;
            } else ac_bitmap_reset(&t->image);
        }
    }
    if (j->picture.pixels) pic_free(j->picture.pixels);
    library_free(&j->library);
    memset(j, 0, sizeof(*j));
    if (!g->quit) ac_window_invalidate(&g->window);
}

static void start_job(Gallery *g, int kind, int index)
{
    Job *j = &g->job;
    AcText name;
    static const unsigned short thread_name[] = {'P','h','o','t','o','R','e','a','d','e','r'};
    j->kind = kind;
    j->index = index;
    if (kind != JobScan) {
        Photo *p = g->library.photos[index];
        j->path_length = p->length;
        memcpy(j->path, p->path, p->length * sizeof(*p->path));
        if (kind == JobThumb) {
            j->width = g->layout.tile_w * 2;
            j->height = (g->layout.tile_h - g->layout.caption) * 2;
        } else {
            j->width = g->layout.width * 2;
            j->height = g->layout.height * 2;
        }
        if (j->width > 2048) j->width = 2048;
        if (j->height > 2048) j->height = 2048;
    }
    ac_text(&name, thread_name, sizeof(thread_name) / sizeof(*thread_name));
    j->os_error = ac_thread_create(&g->thread, &name, gallery_worker, 49152, ac_allocator(), j, 1);
    if (j->os_error) {
        j->result = j->os_error == -4 ? PicMemory : PicUnavailable;
        gallery_finished(g);
        return;
    }
    ac_thread_logon(&g->thread, &g->job_status);
    ac_thread_resume(&g->thread);
}

void gallery_schedule(Gallery *g)
{
    int i, end, next = -1;
    if (g->quit || g->job.kind) return;
    if (g->scan_needed) {
        g->scan_needed = 0; g->scan_error = 0;
        start_job(g, JobScan, -1);
        return;
    }
    if (g->viewer) {
        if (g->library.count && g->selected != g->image_index) start_job(g,JobView,g->selected);
        return;
    }
    end = g->first + g->layout.rows * g->layout.columns;
    if (end > g->library.count) end = g->library.count;
    for (i = g->first; i < end; ++i) {
        Thumbnail *t = slot_for(g,i,0);
        if (t) t->stamp = ++g->use;
        else if (next < 0 || i == g->selected) next = i;
    }
    if (next >= 0) start_job(g, JobThumb, next);
}

void gallery_timer(Gallery *g)
{
    int wanted = g->play && g->viewer && !g->menu && g->image_index == g->selected && !g->quit;
    if (wanted && !g->timer_armed) {
        ac_timer_after(&g->timer, &g->timer_status, 4000000);
        g->timer_armed = 1;
    } else if (!wanted && g->timer_armed) {
        ac_timer_cancel(&g->timer);
        ac_wait(&g->timer_status);
        g->timer_armed = 0;
    }
}
