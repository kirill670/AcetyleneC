#include "gallery.h"
#include <string.h>
#include <stddef.h>

extern void qsort(void *, size_t, size_t, int (*)(const void *, const void *));

void *pic_alloc(int bytes) { return ac_alloc(bytes); }
void pic_free(void *memory) { ac_free(memory); }

static int fold(int c) { return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c; }

static int equals(const unsigned short *s, int length, const char *ascii)
{
    int i;
    for (i = 0; i < length && ascii[i]; ++i) if (fold(s[i]) != ascii[i]) return 0;
    return i == length && !ascii[i];
}

static int supported(const unsigned short *s, int n)
{
    int i = n;
    while (i > 0 && s[i - 1] != '.') --i;
    return i && (equals(s + i, n - i, "jpg") || equals(s + i, n - i, "jpeg") ||
                 equals(s + i, n - i, "jfif") || equals(s + i, n - i, "png") || equals(s + i, n - i, "bmp"));
}

static int compare_photos(const void *a, const void *b)
{
    const Photo *left = *(Photo *const *)a, *right = *(Photo *const *)b;
    int i;
    if (left->demo != right->demo) return left->demo - right->demo;
    if (!left->demo && left->modified != right->modified) return left->modified > right->modified ? -1 : 1;
    for (i = 0; i < left->length && i < right->length; ++i) {
        int d = fold(left->path[i]) - fold(right->path[i]);
        if (d) return d;
    }
    return left->length - right->length;
}

void library_free(Library *lib)
{
    int i;
    for (i = 0; i < lib->count; ++i) ac_free(lib->photos[i]);
    ac_free(lib->photos);
    memset(lib, 0, sizeof(*lib));
}

static int add_photo(Library *lib, const AcEntry *entry, const unsigned short *path, int length, int name, int demo)
{
    Photo *p;
    if (lib->count == lib->capacity) {
        int capacity;
        Photo **photos;
        if (lib->capacity > 0x07ffffff) return PicMemory;
        capacity = lib->capacity ? lib->capacity * 2 : 32;
        photos = lib->photos ? ac_realloc(lib->photos, capacity * sizeof(*photos), 0) : ac_alloc(capacity * sizeof(*photos));
        if (!photos) return PicMemory;
        lib->capacity = capacity;
        lib->photos = photos;
    }
    p = ac_alloc(offsetof(Photo, path) + length * sizeof(*path));
    if (!p) return PicMemory;
    p->modified = entry->modified; p->length = length; p->name = name; p->demo = demo;
    memcpy(p->path, path, length * sizeof(*path));
    lib->photos[lib->count++] = p;
    return PicOk;
}

typedef struct {
    AcHandle *fs;
    Job *job;
    unsigned short path[256];
    AcEntry entry;
} Search;

static int scan_dir(Search *s, int length, int demo, int root)
{
    AcSubSession dir = {{0},0};
    AcText pattern;
    int error, os;
    if (length >= 256) return PicOk;
    s->path[length] = '*';
    ac_text(&pattern, s->path, length + 1);
    os = ac_dir_open(&dir, s->fs, &pattern, AcDirectory);
    if (os) {
        if ((!root || (os != -1 && os != -12 && os != -18)) && !s->job->library.unreadable)
            s->job->library.unreadable = os;
        return PicOk;
    }
    error = PicOk;
    while (!s->job->cancel && !(os = ac_dir_read(&dir, &s->entry))) {
        int n = s->entry.name_length & 0x0fffffff;
        int dir_entry = (s->entry.attributes & AcDirectory) != 0;
        if (n <= 0 || n > 256 - length || (s->entry.attributes & 6)) continue;
        if (dir_entry && (s->entry.name[0] == '.' || equals(s->entry.name,n,"_palbtn") ||
            equals(s->entry.name,n,"_paltbn") || equals(s->entry.name,n,"_thumbnails"))) continue;
        memcpy(s->path + length, s->entry.name, n * sizeof(*s->path));
        if (dir_entry && length + n < 255) {
            s->path[length + n] = '\\';
            error = scan_dir(s, length + n + 1, demo, 0);
        } else if (!dir_entry && supported(s->entry.name,n)) {
            error = add_photo(&s->job->library, &s->entry, s->path, length + n, length, demo);
        }
        if (error) break;
    }
    ac_dir_close(&dir);
    if (os && os != -25 && !s->job->library.unreadable) s->job->library.unreadable = os;
    return s->job->cancel ? PicCancelled : error;
}

int library_scan(Job *job, AcHandle *fs)
{
    static const char *const roots[] = {"\\Images\\","\\DCIM\\","\\Pictures\\","\\Data\\Images\\","\\Data\\Pictures\\","\\Resource\\Apps\\MahoPics\\"};
    AcDriveList list = {0x30000000u,26,{0}};
    Search search;
    int drive, r, error;
    job->os_error = ac_fs_drives(fs, &list);
    if (job->os_error) return PicUnavailable;
    search.fs = fs; search.job = job;
    ac_entry_init(&search.entry);
    for (drive = 0; drive < 26; ++drive) {
        if (!list.data[drive] || drive == 3 || drive == 25) continue;
        search.path[0] = 'A' + drive;
        search.path[1] = ':';
        for (r = 0; r < (int)(sizeof(roots) / sizeof(roots[0])); ++r) {
            int n = 0;
            while (roots[r][n]) { search.path[n + 2] = roots[r][n]; ++n; }
            error = scan_dir(&search, n + 2, r == 5, 1);
            if (error) return error;
        }
    }
    if (job->library.count) qsort(job->library.photos, job->library.count, sizeof(Photo *), compare_photos);
    return PicOk;
}

static int load_picture(Job *job, AcHandle *fs)
{
    AcText path;
    AcSubSession file = {{0},0};
    AcBytes part;
    unsigned char *data = 0;
    int size = 0, read = 0, error = PicUnavailable;
    ac_text(&path, job->path, job->path_length);
    job->os_error = ac_file_open(&file, fs, &path, 3);
    if (job->os_error) return error;
    job->os_error = ac_file_size(&file, &size);
    if (!job->os_error) {
        if (size < 2) error = PicInvalid;
        else if (size > 16 * 1024 * 1024) error = PicTooLarge;
        else if (!(data = pic_alloc(size))) error = PicMemory;
        else {
            while (read < size && !job->cancel) {
                int n = size - read;
                if (n > 65536) n = 65536;
                ac_bytes(&part, data + read, 0, n);
                job->os_error = ac_file_read(&file, &part);
                if (job->os_error) break;
                n = part.type_length & 0x0fffffff;
                if (!n) break;
                read += n;
            }
            if (job->cancel) error = PicCancelled;
            else if (!job->os_error && read == size) error = picture_decode(&job->picture, data, size, job->width, job->height, &job->cancel);
            else if (!job->os_error) error = PicInvalid;
        }
    }
    ac_file_close(&file);
    if (data) pic_free(data);
    return error;
}

int gallery_worker(void *arg)
{
    Job *job = arg;
    AcHandle fs = {0};
    job->os_error = ac_fs_connect(&fs, -1);
    if (job->os_error) job->result = PicUnavailable;
    else {
        job->result = job->kind == JobScan ? library_scan(job,&fs) : load_picture(job,&fs);
        ac_close(&fs);
    }
    return 0;
}
