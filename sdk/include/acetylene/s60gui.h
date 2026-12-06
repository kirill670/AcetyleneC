#ifndef ACETYLENE_S60GUI_H
#define ACETYLENE_S60GUI_H

#include <acetylene/e32c.h>

typedef struct { int x, y; } AcPoint;
typedef struct { int w, h; } AcSize;
typedef struct { int left, top, right, bottom; } AcRect;
typedef struct { unsigned type_length; const unsigned short *data; } AcText;
typedef struct { unsigned type_length; int capacity; unsigned char *data; } AcBytes;
typedef struct { unsigned type_length; int capacity; unsigned char data[28]; } AcDriveList;
typedef struct { int handle; } AcHandle;
typedef struct { AcHandle session; int handle; } AcSubSession;
typedef struct { int handle; void *buffer; } AcWsNode;
typedef struct { AcWsNode node; AcHandle session; } AcWs;
typedef struct { AcWsNode node; AcRect draw_rect; } AcWindow;
typedef struct { void *device_vptr, *map_vptr; AcWsNode node; void *fonts; AcSize twips, pixels; } AcScreen;
typedef struct { void *vptr, *session, *address; unsigned short flags; short uses; int handle, server_handle; } AcBitmap;
typedef struct {
    unsigned name_length;
    unsigned short name[24];
    unsigned flags;
    int height;
    unsigned style;
    void *style_reserved[2];
} AcFontSpec;
typedef struct { volatile int value; unsigned flags; } AcStatus;
typedef struct {
    unsigned attributes;
    int size;
    long long modified;
    unsigned uid[3], name_length;
    unsigned short name[256];
    unsigned reserved[2];
} AcEntry;
typedef struct {
    int type;
    unsigned handle;
    long long time;
    union {
        struct { unsigned code; int scan; unsigned modifiers; int repeats; } key;
        struct { int type; unsigned modifiers; AcPoint position, parent; } pointer;
        int words[8];
    } data;
} AcEvent;
typedef struct { unsigned handle; AcRect rect; } AcRedraw;

enum {
    AcPending = -2147483647, AcDirectory = 0x10, AcColor16MU = 11,
    AcEventKey = 1, AcEventPointer = 5, AcFocusGained = 11, AcScreenChanged = 20,
    AcKeyLeft = 0xf807, AcKeyRight = 0xf808, AcKeyUp = 0xf809, AcKeyDown = 0xf80a,
    AcSoftLeft = 0xf842, AcSoftRight = 0xf843, AcSelect = 0xf845
};

AC_IMPORT(void, ac_text, (AcText *, const unsigned short *, int), "_ZN7TPtrC16C1EPKti");
AC_IMPORT(void, ac_bytes, (AcBytes *, unsigned char *, int, int), "_ZN5TPtr8C1EPhii");
AC_IMPORT(void *, ac_alloc, (int), "_ZN4User5AllocEi");
AC_IMPORT(void *, ac_allocator, (void), "_ZN4User9AllocatorEv");
AC_IMPORT(void, ac_cleanup_delete, (void *), "_ZN12CTrapCleanupD0Ev");
AC_IMPORT(void *, ac_realloc, (void *, int, int), "_ZN4User7ReAllocEPvii");
AC_IMPORT(void, ac_free, (void *), "_ZN4User4FreeEPv");
AC_IMPORT(void, ac_close, (AcHandle *), "_ZN11RHandleBase5CloseEv");
AC_IMPORT(void, ac_wait, (AcStatus *), "_ZN4User14WaitForRequestER14TRequestStatus");
AC_IMPORT(void, ac_wait_many, (AcStatus **, int), "_ZN4User15WaitForNRequestEPP14TRequestStatusi");
AC_IMPORT(void, ac_rendezvous, (int), "_ZN8RProcess10RendezvousEi");
AC_IMPORT(int, ac_thread_create, (AcHandle *, const AcText *, int (*)(void *), int, void *, void *, int), "_ZN7RThread6CreateERK7TDesC16PFiPvEiP10RAllocatorS3_10TOwnerType");
AC_IMPORT(void, ac_thread_logon, (const AcHandle *, AcStatus *), "_ZNK7RThread5LogonER14TRequestStatus");
AC_IMPORT(void, ac_thread_resume, (const AcHandle *), "_ZNK7RThread6ResumeEv");
AC_IMPORT(int, ac_thread_exit_type, (const AcHandle *), "_ZNK7RThread8ExitTypeEv");
AC_IMPORT(int, ac_timer_create, (AcHandle *), "_ZN6RTimer11CreateLocalEv");
AC_IMPORT(void, ac_timer_after, (AcHandle *, AcStatus *, int), "_ZN6RTimer5AfterER14TRequestStatus27TTimeIntervalMicroSeconds32");
AC_IMPORT(void, ac_timer_cancel, (AcHandle *), "_ZN6RTimer6CancelEv");

AC_IMPORT(int, ac_fs_connect, (AcHandle *, int), "_ZN3RFs7ConnectEi");
AC_IMPORT(int, ac_fs_drives, (const AcHandle *, AcDriveList *), "_ZNK3RFs9DriveListER5TBuf8ILi26EE");
AC_IMPORT(int, ac_dir_open, (AcSubSession *, AcHandle *, const AcText *, unsigned), "_ZN4RDir4OpenER3RFsRK7TDesC16j");
AC_IMPORT(int, ac_dir_read, (const AcSubSession *, AcEntry *), "_ZNK4RDir4ReadER6TEntry");
AC_IMPORT(void, ac_dir_close, (AcSubSession *), "_ZN4RDir5CloseEv");
AC_IMPORT(void, ac_entry_init, (AcEntry *), "_ZN6TEntryC1Ev");
AC_IMPORT(int, ac_file_open, (AcSubSession *, AcHandle *, const AcText *, unsigned), "_ZN5RFile4OpenER3RFsRK7TDesC16j");
AC_IMPORT(int, ac_file_size, (const AcSubSession *, int *), "_ZNK5RFile4SizeERi");
AC_IMPORT(int, ac_file_read, (const AcSubSession *, AcBytes *), "_ZNK5RFile4ReadER5TDes8");
AC_IMPORT(void, ac_file_close, (AcSubSession *), "_ZN5RFile5CloseEv");

AC_IMPORT(void, ac_ws_init, (AcWs *), "_ZN10RWsSessionC1Ev");
AC_IMPORT(int, ac_ws_connect, (AcWs *), "_ZN10RWsSession7ConnectEv");
AC_IMPORT(void, ac_ws_close, (AcWs *), "_ZN10RWsSession5CloseEv");
AC_IMPORT(void, ac_ws_flush, (AcWs *), "_ZN10RWsSession5FlushEv");
AC_IMPORT(void, ac_event_ready, (AcWs *, AcStatus *), "_ZN10RWsSession10EventReadyEP14TRequestStatus");
AC_IMPORT(void, ac_event_cancel, (AcWs *), "_ZN10RWsSession16EventReadyCancelEv");
AC_IMPORT(void, ac_get_event, (AcWs *, AcEvent *), "_ZN10RWsSession8GetEventER8TWsEvent");
AC_IMPORT(void, ac_redraw_ready, (AcWs *, AcStatus *), "_ZN10RWsSession11RedrawReadyEP14TRequestStatus");
AC_IMPORT(void, ac_redraw_cancel, (AcWs *), "_ZN10RWsSession17RedrawReadyCancelEv");
AC_IMPORT(void, ac_get_redraw, (AcWs *, AcRedraw *), "_ZN10RWsSession9GetRedrawER14TWsRedrawEvent");
AC_IMPORT(void, ac_group_init, (AcWsNode *, AcWs *), "_ZN12RWindowGroupC1ER10RWsSession");
AC_IMPORT(int, ac_group_create, (AcWsNode *, unsigned, int), "_ZN12RWindowGroup9ConstructEmi");
AC_IMPORT(int, ac_group_name, (AcWsNode *, const AcText *), "_ZN12RWindowGroup7SetNameERK7TDesC16");
AC_IMPORT(void, ac_group_foreground, (AcWsNode *, int), "_ZN12RWindowGroup14AutoForegroundEi");
AC_IMPORT(int, ac_group_screen_events, (AcWsNode *), "_ZN12RWindowGroup24EnableScreenChangeEventsEv");
AC_IMPORT(void, ac_node_front, (AcWsNode *, int), "_ZN15RWindowTreeNode18SetOrdinalPositionEi");
AC_IMPORT(void, ac_node_close, (AcWsNode *), "_ZN15RWindowTreeNode5CloseEv");
AC_IMPORT(void, ac_window_init, (AcWindow *, AcWs *), "_ZN7RWindowC1ER10RWsSession");
AC_IMPORT(int, ac_window_create, (AcWindow *, const AcWsNode *, unsigned), "_ZN7RWindow9ConstructERK15RWindowTreeNodem");
AC_IMPORT(int, ac_window_extent, (AcWindow *, const AcPoint *, const AcSize *), "_ZN11RWindowBase12SetExtentErrERK6TPointRK5TSize");
AC_IMPORT(void, ac_window_activate, (AcWindow *), "_ZN11RWindowBase8ActivateEv");
AC_IMPORT(void, ac_window_visible, (AcWindow *, int), "_ZN11RWindowBase10SetVisibleEi");
AC_IMPORT(void, ac_window_invalidate, (AcWindow *), "_ZN7RWindow10InvalidateEv");
AC_IMPORT(void, ac_window_begin, (AcWindow *, const AcRect *), "_ZN7RWindow11BeginRedrawERK5TRect");
AC_IMPORT(void, ac_window_end, (AcWindow *), "_ZN7RWindow9EndRedrawEv");

AC_IMPORT(int, ac_fbs_connect, (void), "_ZN11RFbsSession7ConnectEv");
AC_IMPORT(void, ac_fbs_disconnect, (void), "_ZN11RFbsSession10DisconnectEv");
AC_IMPORT(void, ac_screen_init, (AcScreen *, AcWs *), "_ZN15CWsScreenDeviceC1ER10RWsSession");
AC_IMPORT(int, ac_screen_construct, (AcScreen *), "_ZN15CWsScreenDevice9ConstructEv");
AC_IMPORT(void, ac_screen_destroy, (AcScreen *), "_ZN15CWsScreenDeviceD1Ev");
AC_IMPORT(void, ac_screen_size, (AcSize *, const AcScreen *), "_ZNK15CWsScreenDevice12SizeInPixelsEv");
AC_IMPORT(int, ac_screen_mode, (const AcScreen *), "_ZNK15CWsScreenDevice17CurrentScreenModeEv");
AC_IMPORT(void, ac_screen_set_mode, (AcScreen *, int), "_ZN15CWsScreenDevice16SetAppScreenModeEi");
AC_IMPORT(int, ac_gc_create, (AcScreen *, void **), "_ZN15CWsScreenDevice13CreateContextERP16CGraphicsContext");
AC_IMPORT(void, ac_gc_delete, (void *), "_ZN9CWindowGcD0Ev");
AC_IMPORT(void, ac_gc_activate, (void *, AcWindow *), "_ZN9CWindowGc8ActivateER15RDrawableWindow");
AC_IMPORT(void, ac_gc_deactivate, (void *), "_ZN9CWindowGc10DeactivateEv");
AC_IMPORT(void, ac_gc_brush, (void *, const unsigned *), "_ZN9CWindowGc13SetBrushColorERK4TRgb");
AC_IMPORT(void, ac_gc_brush_style, (void *, int), "_ZN9CWindowGc13SetBrushStyleEN16CGraphicsContext11TBrushStyleE");
AC_IMPORT(void, ac_gc_pen, (void *, const unsigned *), "_ZN9CWindowGc11SetPenColorERK4TRgb");
AC_IMPORT(void, ac_gc_pen_style, (void *, int), "_ZN9CWindowGc11SetPenStyleEN16CGraphicsContext9TPenStyleE");
AC_IMPORT(void, ac_gc_rect, (void *, const AcRect *), "_ZN9CWindowGc8DrawRectERK5TRect");
AC_IMPORT(void, ac_gc_image, (void *, const AcRect *, const AcBitmap *, const AcRect *), "_ZN9CWindowGc10DrawBitmapERK5TRectPK10CFbsBitmapS2_");
AC_IMPORT(void, ac_gc_text, (void *, const AcText *, const AcPoint *), "_ZN9CWindowGc8DrawTextERK7TDesC16RK6TPoint");
AC_IMPORT(void, ac_gc_font, (void *, const void *), "_ZN9CWindowGc7UseFontEPK5CFont");
AC_IMPORT(void, ac_gc_discard_font, (void *), "_ZN9CWindowGc11DiscardFontEv");
AC_IMPORT(void, ac_font_spec, (AcFontSpec *, const AcText *, int), "_ZN9TFontSpecC1ERK7TDesC16i");
AC_IMPORT(int, ac_font_get, (AcScreen *, void **, const AcFontSpec *), "_ZN15CWsScreenDevice22GetNearestFontInPixelsERP5CFontRK9TFontSpec");
AC_IMPORT(void, ac_font_release, (AcScreen *, void *), "_ZN15CWsScreenDevice11ReleaseFontEP5CFont");
AC_IMPORT(int, ac_font_width, (const void *, const AcText *), "_ZNK5CFont17TextWidthInPixelsERK7TDesC16");
AC_IMPORT(int, ac_font_ascent, (const void *), "_ZNK5CFont14AscentInPixelsEv");
AC_IMPORT(void, ac_bitmap_init, (AcBitmap *), "_ZN10CFbsBitmapC1Ev");
AC_IMPORT(void, ac_bitmap_destroy, (AcBitmap *), "_ZN10CFbsBitmapD1Ev");
AC_IMPORT(void, ac_bitmap_reset, (AcBitmap *), "_ZN10CFbsBitmap5ResetEv");
AC_IMPORT(int, ac_bitmap_create, (AcBitmap *, const AcSize *, int), "_ZN10CFbsBitmap6CreateERK5TSize12TDisplayMode");
AC_IMPORT(void, ac_bitmap_row, (const AcBitmap *, AcBytes *, int), "_ZNK10CFbsBitmap11SetScanLineER5TDes8i");

#endif
