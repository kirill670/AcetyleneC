#include "gallery.h"

static int clamp(int value, int lo, int hi)
{
    return value < lo ? lo : (value > hi ? hi : value);
}

void gallery_reveal(Gallery *g)
{
    int cols = g->layout.columns, rows = g->layout.rows;
    int total_rows = (g->library.count + cols - 1) / cols;
    int selected_row = g->selected / cols, first_row = g->first / cols;
    if (selected_row < first_row) first_row = selected_row;
    if (selected_row >= first_row + rows) first_row = selected_row - rows + 1;
    g->first = clamp(first_row, 0, total_rows > rows ? total_rows - rows : 0) * cols;
}

void gallery_layout(Gallery *g, int width, int height)
{
    Layout *l = &g->layout;
    int shorter = width < height ? width : height, available;
    l->width = width; l->height = height;
    l->unit = clamp((shorter + 15) / 30, 5, 16);
    l->margin = l->unit + l->unit / 2;
    l->gap = clamp(l->unit / 2, 3, 8);
    l->footer = 3 * l->unit + 2;
    l->top = 9 * l->unit;
    l->columns = width * 10 >= height * 13 ? 4 : (width > height ? 3 : 2);
    l->tile_w = (width - 2 * l->margin - (l->columns - 1) * l->gap) / l->columns;
    l->caption = 2 * l->unit + 3;
    available = height - l->footer - l->top;
    l->rows = clamp((available + l->gap) / (l->tile_w * 2 / 3 + l->caption + l->gap), 1, 4);
    l->tile_h = (available - (l->rows - 1) * l->gap) / l->rows;
    gallery_reveal(g);
}

void gallery_step(Gallery *g, int delta)
{
    int count = g->library.count, next;
    if (!count) return;
    if (g->viewer) {
        next = (g->selected + delta + count) % count;
    } else {
        next = clamp(g->selected + delta, 0, count - 1);
    }
    if (next != g->selected) {
        g->selected = next;
        g->pan_x = g->pan_y = 0;
        if (g->job.kind == JobView) g->job.cancel = 1;
        gallery_reveal(g);
    }
}

int gallery_menu(const Gallery *g, int *items)
{
    int n = 0;
    if (g->viewer) {
        items[n++] = MenuZoom; items[n++] = MenuChrome;
        if (g->library.count > 1) items[n++] = MenuPlay;
    } else if (g->library.count) {
        items[n++] = MenuOpen;
        if (g->library.count > 1) items[n++] = MenuPlay;
    }
    items[n++] = MenuRefresh; items[n++] = MenuExit;
    return n;
}

const char *gallery_action(int action, const Gallery *g)
{
    switch (action) {
    case MenuOpen: return "Open photo";
    case MenuZoom: return g->zoom ? "Fit to screen" : "Zoom in";
    case MenuChrome: return g->hidden ? "Show controls" : "Hide controls";
    case MenuPlay: return g->play ? "Stop slideshow" : "Start slideshow";
    case MenuRefresh: return "Refresh collection";
    default: return "Exit MahoPics";
    }
}

static void action(Gallery *g, int id)
{
    g->menu = 0;
    switch (id) {
    case MenuOpen:
        g->viewer = 1;
        if (g->job.kind == JobThumb) g->job.cancel = 1;
        break;
    case MenuZoom:
        g->zoom = !g->zoom;
        g->pan_x = g->pan_y = 0;
        break;
    case MenuChrome:
        g->hidden = !g->hidden;
        break;
    case MenuPlay:
        g->viewer = 1; g->play = !g->play;
        g->zoom = 0; g->pan_x = g->pan_y = 0;
        if (g->job.kind == JobThumb) g->job.cancel = 1;
        break;
    case MenuRefresh:
        g->viewer = g->zoom = g->hidden = g->play = 0;
        g->scan_needed = 1;
        if (g->job.kind) g->job.cancel = 1;
        break;
    case MenuExit:
        g->quit = 1;
        break;
    }
}

void gallery_key(Gallery *g, int key)
{
    int back = key == AcSoftRight || key == 27 || key == 8;
    int select = key == AcSelect || key == 13 || key == '5';
    if (g->menu) {
        int items[6], count = gallery_menu(g, items);
        if (back) g->menu = 0;
        else if (key == AcKeyUp || key == '2') g->menu_row = (g->menu_row + count - 1) % count;
        else if (key == AcKeyDown || key == '8') g->menu_row = (g->menu_row + 1) % count;
        else if (select || key == AcSoftLeft) action(g, items[g->menu_row]);
    } else if (back) {
        if (g->viewer) {
            g->viewer = g->zoom = g->play = g->hidden = 0;
            if (g->job.kind == JobView) g->job.cancel = 1;
        } else g->quit = 1;
    } else if (key == AcSoftLeft) {
        g->menu = 1; g->menu_row = 0;
    } else if (select) {
        if (g->viewer) action(g, MenuZoom);
        else if (g->library.count) action(g, MenuOpen);
        else if (g->job.kind != JobScan) action(g, MenuRefresh);
    } else if (key == '0') {
        action(g, g->viewer ? MenuChrome : MenuRefresh);
    } else if (g->viewer && (key == '1' || key == '3')) {
        gallery_step(g, key == '1' ? -1 : 1);
    } else if (key == AcKeyLeft || key == '4' || key == AcKeyRight || key == '6') {
        int delta = (key == AcKeyLeft || key == '4') ? -1 : 1;
        if (g->viewer && g->zoom) g->pan_x = clamp(g->pan_x + delta * 200, -1000, 1000);
        else gallery_step(g, delta);
    } else if (key == AcKeyUp || key == '2' || key == AcKeyDown || key == '8') {
        int delta = (key == AcKeyUp || key == '2') ? -1 : 1;
        if (!g->viewer) gallery_step(g, delta * g->layout.columns);
        else if (g->zoom) g->pan_y = clamp(g->pan_y + delta * 200, -1000, 1000);
        else gallery_step(g, delta);
    }
}

void gallery_tap(Gallery *g, int x, int y)
{
    Layout *l = &g->layout;
    int col, row, index;
    if (g->menu) {
        int items[6], n = gallery_menu(g,items), h = l->unit * 4;
        int top = l->height - l->footer - n * h;
        if (y >= top && y < l->height - l->footer && x < l->width - l->margin * 2) {
            g->menu_row = (y - top) / h; action(g, items[g->menu_row]);
        } else g->menu = 0;
    } else if ((!g->viewer || !g->hidden) && y >= l->height - l->footer) {
        gallery_key(g, x < l->width / 2 ? AcSoftLeft : AcSoftRight);
    } else if (g->viewer) {
        if (x < l->width / 4) gallery_step(g, -1);
        else if (x > l->width * 3 / 4) gallery_step(g, 1);
        else action(g, MenuChrome);
    } else if (y >= l->top && x >= l->margin && x < l->width - l->margin) {
        col = (x - l->margin) / (l->tile_w + l->gap);
        row = (y - l->top) / (l->tile_h + l->gap);
        index = g->first + row * l->columns + col;
        if (col < l->columns && row < l->rows && index < g->library.count &&
            (x - l->margin) % (l->tile_w + l->gap) < l->tile_w &&
            (y - l->top) % (l->tile_h + l->gap) < l->tile_h) {
            g->selected = index;
            action(g, MenuOpen);
        }
    }
}

const char *gallery_problem(int error, int os)
{
    switch (error) {
    case PicInvalid: return "Damaged image";
    case PicUnsupported: return "Unsupported encoding";
    case PicMemory: return "Out of memory";
    case PicTooLarge: return "Image is too large";
    case PicUnavailable:
        if (os == -1 || os == -12) return "File was moved";
        if (os == -18) return "Drive unavailable";
        if (os == -46 || os == -21) return "Access denied";
        return "Cannot read file";
    default: return "Cannot open image";
    }
}
