#include "gallery.h"
#include <string.h>

enum {
    Background = 0xff141619u, Panel = 0xff25282cu, EmptyTile = 0xff202328u,
    Text = 0xfff7f7f5u, Subtle = 0xffbbc0c4u, Accent = 0xffffaa55u, Black = 0xff090a0cu
};

static void fill(Gallery *g, int x, int y, int w, int h, unsigned color)
{
    AcRect r;
    if (w <= 0 || h <= 0) return;
    r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
    ac_gc_pen_style(g->gc, 0);
    ac_gc_brush_style(g->gc, 1);
    ac_gc_brush(g->gc, &color);
    ac_gc_rect(g->gc, &r);
}

static void label(Gallery *g, int font, int x, int top, int width, unsigned color,
                  const unsigned short *s, int n, int right)
{
    AcPoint pos;
    AcText text;
    unsigned short shortened[257];
    int lo = 0, hi = n, used = 0;
    if (!n || width <= 0 || !g->fonts[font]) return;
    ac_text(&text, s, n);
    if (ac_font_width(g->fonts[font], &text) > width) {
        shortened[0] = 0x2026;
        ac_text(&text, shortened, 1);
        if (ac_font_width(g->fonts[font], &text) > width) return;
        while (lo < hi) {
            int m = (lo + hi + 1) / 2;
            memcpy(shortened, s, m * sizeof(*s));
            shortened[m] = 0x2026;
            ac_text(&text, shortened, m + 1);
            if (ac_font_width(g->fonts[font], &text) <= width) lo = m;
            else hi = m - 1;
        }
        used = lo;
        if (used && s[used - 1] >= 0xd800 && s[used - 1] <= 0xdbff) --used;
        memcpy(shortened, s, used * sizeof(*s));
        shortened[used] = 0x2026;
        ac_text(&text, shortened, used + 1);
    }
    pos.x = right ? x + width - ac_font_width(g->fonts[font], &text) : x;
    pos.y = top + ac_font_ascent(g->fonts[font]);
    ac_gc_pen_style(g->gc, 1);
    ac_gc_pen(g->gc, &color);
    ac_gc_brush_style(g->gc, 0);
    ac_gc_font(g->gc, g->fonts[font]);
    ac_gc_text(g->gc, &text, &pos);
}

static void ascii(Gallery *g, int f, int x, int y, int w, unsigned color, const char *s, int right)
{
    unsigned short buffer[80];
    int n = 0;
    while (*s && n < 80) buffer[n++] = (unsigned char)*s++;
    label(g, f, x, y, w, color, buffer, n, right);
}

static char *number(char *p, int value)
{
    char digits[12];
    int n = 0;
    do { digits[n++] = (char)('0' + value % 10); value /= 10; } while (value);
    while (n) *p++ = digits[--n];
    *p = 0;
    return p;
}

static void filename(Gallery *g, int f, int index, int x, int y, int w, unsigned color)
{
    Photo *p = g->library.photos[index];
    label(g, f, x, y, w, color, p->path + p->name, p->length - p->name, 0);
}

static void draw_image(Gallery *g, AcBitmap *image, int iw, int ih, AcRect dest, int crop, int zoom)
{
    int w = dest.right - dest.left, h = dest.bottom - dest.top, sw = iw, sh = ih;
    AcRect src;
    if (w <= 0 || h <= 0 || iw <= 0 || ih <= 0) return;
    if (crop || zoom) {
        if (iw * h > ih * w) sw = ih * w / h;
        else sh = iw * h / w;
        if (zoom) { sw = (sw + 1) / 2; sh = (sh + 1) / 2; }
        if (sw < 1) sw = 1;
        if (sh < 1) sh = 1;
    } else {
        if (iw * h >= ih * w) h = (ih * w + iw / 2) / iw;
        else w = (iw * h + ih / 2) / ih;
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        dest.left += (dest.right - dest.left - w) / 2;
        dest.top += (dest.bottom - dest.top - h) / 2;
        dest.right = dest.left + w; dest.bottom = dest.top + h;
    }
    src.left = (iw - sw) * (zoom ? 1000 + g->pan_x : 1000) / 2000;
    src.top = (ih - sh) * (zoom ? 1000 + g->pan_y : 1000) / 2000;
    src.right = src.left + sw; src.bottom = src.top + sh;
    ac_gc_image(g->gc, &dest, image, &src);
}

static void footer(Gallery *g, const char *left, const char *right)
{
    Layout *l = &g->layout;
    int y = l->height - l->footer;
    fill(g, 0, y, l->width, l->footer, Panel);
    ascii(g, 1, l->margin, y + l->unit / 2, l->width / 2 - l->margin, Text, left, 0);
    ascii(g, 1, l->width / 2, y + l->unit / 2, l->width / 2 - l->margin, Text, right, 1);
}

static void tile(Gallery *g, int index)
{
    Layout *l = &g->layout;
    int at = index - g->first, i, selected = index == g->selected;
    int x = l->margin + (at % l->columns) * (l->tile_w + l->gap);
    int y = l->top + (at / l->columns) * (l->tile_h + l->gap);
    int photo_h = l->tile_h - l->caption;
    int border = selected ? 2 : 0;
    AcRect r = {x + border, y + border, x + l->tile_w - border, y + photo_h};
    Thumbnail *t = 0;
    for (i = 0; i < CacheSize; ++i) if (g->cache[i].index == index) { t = &g->cache[i]; break; }
    fill(g, x,y,l->tile_w,l->tile_h,selected ? Accent : Panel);
    fill(g, r.left,r.top,r.right-r.left,r.bottom-r.top,EmptyTile);
    if (t && !t->error) draw_image(g,&t->image,t->width,t->height,r,1,0);
    else if (t) ascii(g,0,x+l->gap,y+photo_h/2-l->unit,l->tile_w-2*l->gap,Subtle,"Unavailable",0);
    else fill(g, x + l->tile_w/2 - l->unit, y + photo_h/2, 2*l->unit, 2, Subtle);
    filename(g,0,index,x+l->gap,y+photo_h+2,l->tile_w-2*l->gap,selected ? Black : Text);
}

static void collection(Gallery *g)
{
    Layout *l = &g->layout;
    int i, bottom = g->first + l->rows * l->columns;
    char count[32], *p;
    const char *status;
    fill(g,0,0,l->width,l->height,Background);
    ascii(g,0,l->margin,l->unit,l->width/2,Accent,"MahoPics",0);
    ascii(g,2,l->margin,3*l->unit,l->width-2*l->margin,Text,"Collection",0);
    p = number(count,g->library.count);
    strcpy(p,g->library.count == 1 ? " photo" : " photos");
    status = g->job.kind == JobScan || g->scan_needed ? "Scanning..." :
             (g->scan_error || g->library.unreadable ? "Scan incomplete" : count);
    ascii(g,0,l->width/2,l->unit,l->width/2-l->margin,Subtle,status,1);
    fill(g,l->margin,l->top-l->unit,l->unit*4,2,Accent);
    if (bottom > g->library.count) bottom = g->library.count;
    for (i = g->first; i < bottom; ++i) tile(g,i);
    if (!g->library.count) {
        int y = l->top + l->unit * 2, w = l->width - 2*l->margin;
        const char *title = g->job.kind == JobScan || g->scan_needed ? "Looking for photos" :
                            (g->scan_error || g->library.unreadable ? "Storage unavailable" : "No photos yet");
        ascii(g,1,l->margin,y,w,Text,title,0);
        ascii(g,0,l->margin,y+3*l->unit,w,Subtle,"Images, DCIM or Pictures",0);
        ascii(g,0,l->margin,y+5*l->unit,w,Subtle,"Phone and memory card",0);
    }
    footer(g,"Options","Exit");
}

static void viewer(Gallery *g)
{
    Layout *l = &g->layout;
    int ready = g->image_index == g->selected, w = l->width-2*l->margin;
    int top = g->hidden ? 0 : 6*l->unit, bottom = l->height - (g->hidden ? 0 : l->footer);
    AcRect dest = {0,top,l->width,bottom};
    char status[60], *p;
    fill(g,0,0,l->width,l->height,Black);
    if (ready && !g->image_error) draw_image(g,&g->image,g->image_w,g->image_h,dest,0,g->zoom);
    else ascii(g,1,l->margin,top+(bottom-top)/2-l->unit,w,Subtle,
               ready ? gallery_problem(g->image_error,g->image_os_error) : "Opening photo...",0);
    if (g->hidden) return;
    fill(g,0,0,l->width,top,Background);
    filename(g,1,g->selected,l->margin,l->unit/2,w,Text);
    p = number(status,g->selected+1); *p++ = ' '; *p++ = '/'; *p++ = ' ';
    p = number(p,g->library.count);
    if (ready && !g->image_error) {
        *p++ = ' '; *p++ = ' '; p = number(p,g->original_w); *p++ = 'x'; number(p,g->original_h);
    }
    ascii(g,0,l->margin,3*l->unit,w,Subtle,status,0);
    if (g->play || g->zoom) ascii(g,0,l->width/2,3*l->unit,l->width/2-l->margin,Accent,g->play ? "Slideshow" : "Zoom",1);
    footer(g,"Options","Back");
}

void gallery_draw(Gallery *g)
{
    Layout *l = &g->layout;
    if (g->viewer && g->library.count) viewer(g); else collection(g);
    if (g->menu) {
        int items[6], count = gallery_menu(g,items), h = l->unit*4, i;
        int y = l->height-l->footer-count*h, width = l->width-2*l->margin;
        fill(g,0,y,width,count*h,Panel);
        for (i = 0; i < count; ++i) {
            if (i == g->menu_row) fill(g,0,y+i*h,width,h,Accent);
            ascii(g,1,l->margin,y+i*h+l->unit/2,width-2*l->margin,
                  i == g->menu_row ? Black : Text,gallery_action(items[i],g),0);
        }
        footer(g,"Select","Cancel");
    }
    ac_gc_discard_font(g->gc);
}
