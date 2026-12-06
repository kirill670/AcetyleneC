#include "gallery.h"
#include <string.h>

static int configure_screen(Gallery *g)
{
    static const unsigned short face[] = {'S','6','0',' ','S','a','n','s'};
    AcPoint origin = {0,0};
    AcSize size;
    AcText family;
    int i, error, px[3], previous_w = g->layout.width, previous_h = g->layout.height;
    ac_screen_set_mode(&g->screen, ac_screen_mode(&g->screen));
    ac_screen_size(&size, &g->screen);
    if (size.w < 96 || size.h < 120 || size.w > 2048 || size.h > 2048) return -5;
    error = ac_window_extent(&g->window, &origin, &size);
    if (error) return error;
    gallery_layout(g,size.w,size.h);
    px[0] = g->layout.unit * 3 / 2 + 1;
    px[1] = g->layout.unit * 2 + 1;
    px[2] = g->layout.unit * 7 / 2;
    ac_text(&family,face,sizeof(face) / sizeof(*face));
    for (i = 0; i < 3; ++i) {
        AcFontSpec spec;
        void *font = 0;
        if (g->font_px[i] == px[i]) continue;
        ac_font_spec(&spec,&family,px[i]);
        error = ac_font_get(&g->screen,&font,&spec);
        if (error) return error;
        if (g->fonts[i]) ac_font_release(&g->screen,g->fonts[i]);
        g->fonts[i] = font; g->font_px[i] = px[i];
    }
    if (previous_w && (previous_w != size.w || previous_h != size.h)) {
        if (g->job.kind == JobView || g->job.kind == JobThumb) g->job.cancel = 1;
        g->image_index = -1;
        for (i = 0; i < CacheSize; ++i) {
            ac_bitmap_reset(&g->cache[i].image);
            g->cache[i].index = -1;
        }
    }
    return 0;
}

static int event(Gallery *g)
{
    AcEvent e;
    ac_get_event(&g->ws,&e);
    switch (e.type) {
    case AcEventKey: gallery_key(g,e.data.key.code); break;
    case AcEventPointer:
        if (e.handle == 2 && e.data.pointer.type == 1)
            gallery_tap(g,e.data.pointer.position.x,e.data.pointer.position.y);
        break;
    case AcScreenChanged: {
        int error = configure_screen(g);
        if (error) return error;
        break;
    }
    case AcFocusGained: break;
    case 10: g->play = 0; break;
    case 1000:
        if (e.data.words[0] == 1) g->quit = 1;
        break;
    case 900:
        if (e.data.words[0] == 100) g->quit = 1;
        break;
    default: return 0;
    }
    if (!g->quit) ac_window_invalidate(&g->window);
    return 0;
}

static void redraw(Gallery *g)
{
    AcRedraw e;
    ac_get_redraw(&g->ws,&e);
    if (e.handle != 2) return;
    ac_gc_activate(g->gc,&g->window);
    ac_window_begin(&g->window,&e.rect);
    gallery_draw(g);
    ac_window_end(&g->window);
    ac_gc_deactivate(g->gc);
}

static int run(Gallery *g)
{
    int error = 0, events_live = 1, redraw_live = 1;
    ac_event_ready(&g->ws,&g->event_status);
    ac_redraw_ready(&g->ws,&g->redraw_status);
    g->scan_needed = 1;
    while (!g->quit && !error) {
        AcStatus *pending[4];
        int n = 0;
        gallery_schedule(g);
        gallery_timer(g);
        pending[n++] = &g->event_status;
        pending[n++] = &g->redraw_status;
        if (g->thread.handle) pending[n++] = &g->job_status;
        if (g->timer_armed) pending[n++] = &g->timer_status;
        ac_ws_flush(&g->ws);
        ac_wait_many(pending,n);
        if (g->event_status.value != AcPending) {
            events_live = 0;
            error = g->event_status.value;
            if (!error) error = event(g);
            if (!error && !g->quit) {
                ac_event_ready(&g->ws,&g->event_status);
                events_live = 1;
            }
        } else if (g->redraw_status.value != AcPending) {
            redraw_live = 0;
            error = g->redraw_status.value;
            if (!error) {
                redraw(g);
                ac_redraw_ready(&g->ws,&g->redraw_status);
                redraw_live = 1;
            }
        } else if (g->thread.handle && g->job_status.value != AcPending) {
            gallery_finished(g);
        } else if (g->timer_armed && g->timer_status.value != AcPending) {
            g->timer_armed = 0;
            if (!g->timer_status.value) gallery_step(g,1); else g->play = 0;
            ac_window_invalidate(&g->window);
        }
    }
    g->quit = 1;
    if (events_live) { ac_event_cancel(&g->ws); ac_wait(&g->event_status); }
    if (redraw_live) { ac_redraw_cancel(&g->ws); ac_wait(&g->redraw_status); }
    gallery_timer(g);
    if (g->thread.handle) {
        g->job.cancel = 1;
        ac_wait(&g->job_status);
        gallery_finished(g);
    }
    return error;
}

GLDEF_C TInt E32Main(void)
{
    static const unsigned short group_name[] = {
        '5','0',0,'e','2','c','7','0','0','3','2',0,'M','a','h','o','P','i','c','s',0
    };
    Gallery g;
    AcText name;
    void *cleanup;
    int error, i, stage = 0, launched = 0;
    memset(&g,0,sizeof(g));
    cleanup = CTrapCleanup_New();
    if (!cleanup) { ac_rendezvous(-4); return -4; }
    ac_ws_init(&g.ws);
    error = ac_ws_connect(&g.ws);
    if (error) goto done;
    stage = 1;
    error = ac_fbs_connect();
    if (error) goto done;
    stage = 2;
    ac_screen_init(&g.screen,&g.ws);
    stage = 3;
    error = ac_screen_construct(&g.screen);
    if (error) goto done;
    error = ac_gc_create(&g.screen,&g.gc);
    if (error) goto done;
    ac_group_init(&g.group,&g.ws);
    error = ac_group_create(&g.group,1,1);
    if (error) goto done;
    stage = 4;
    ac_text(&name,group_name,sizeof(group_name) / sizeof(*group_name));
    error = ac_group_name(&g.group,&name);
    if (error) goto done;
    ac_group_foreground(&g.group,1);
    error = ac_group_screen_events(&g.group);
    if (error) goto done;
    ac_window_init(&g.window,&g.ws);
    error = ac_window_create(&g.window,&g.group,2);
    if (error) goto done;
    stage = 5;
    error = configure_screen(&g);
    if (error) goto done;
    error = ac_timer_create(&g.timer);
    if (error) goto done;
    ac_bitmap_init(&g.image);
    g.image_index = -1;
    for (i = 0; i < CacheSize; ++i) { ac_bitmap_init(&g.cache[i].image); g.cache[i].index = -1; }
    stage = 6;
    ac_window_activate(&g.window);
    ac_window_visible(&g.window,1);
    ac_node_front(&g.group,0);
    ac_window_invalidate(&g.window);
    ac_ws_flush(&g.ws);
    ac_rendezvous(0); launched = 1;
    error = run(&g);
done:
    if (!launched) ac_rendezvous(error);
    if (stage >= 6) {
        for (i = 0; i < CacheSize; ++i) ac_bitmap_destroy(&g.cache[i].image);
        ac_bitmap_destroy(&g.image);
        ac_close(&g.timer);
    }
    library_free(&g.library);
    if (stage >= 5) ac_node_close(&g.window.node);
    if (stage >= 4) ac_node_close(&g.group);
    if (g.gc) ac_gc_delete(g.gc);
    for (i = 0; i < 3; ++i) if (g.fonts[i]) ac_font_release(&g.screen,g.fonts[i]);
    if (stage >= 3) ac_screen_destroy(&g.screen);
    if (stage >= 2) ac_fbs_disconnect();
    if (stage >= 1) ac_ws_close(&g.ws);
    ac_cleanup_delete(cleanup);
    return error;
}
