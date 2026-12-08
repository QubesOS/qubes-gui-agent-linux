/*
 * Unit test of the pixmap allocation of the dummyqbs driver.
 *
 * Only window contents are sent to the GUI domain: dump_window_grant_refs()
 * (xf86-input-mfndev) sends the grants of the window pixmap, which composite
 * allocates with CREATE_PIXMAP_USAGE_BACKING_PIXMAP.  Those pixmaps must be
 * backed by grant pages; all other pixmaps (client pixmaps, scratch pixmaps,
 * glyphs, ...) must use ordinary memory.
 *
 * The driver (driver.c) runs against the stubs of the X server and
 * libxengnttab below; stubs.c aborts on any other X server function.
 */
#include "xorg-server.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xf86.h"
#include "fb.h"
#include "picturestr.h"
#include "scrnintstr.h"
#include "servermd.h"
#include "../src/dummy.h"
#include "driver.h"

#define TEST_GUI_DOMID 7
#define TEST_PAGE_SIZE 4096
#define MAX_SHARED 8

/* X server globals referenced by the driver */
PaddingInfo PixmapWidthPaddingInfo[33];
DevPrivateKeyRec PictureScreenPrivateKeyRec;
ClientPtr serverClient;
unsigned long serverGeneration;

static ScreenRec test_screen;
static ScrnInfoRec test_scrn;
static DUMMYRec test_dummy;
static char test_xgs; /* stands in for the xengntshr_handle */

static struct {
    int fb_create, fb_destroy;
    int share_calls, unshare_calls;
    long live_pages;
    int fail_share;
} st;

static struct {
    void *addr;
    uint32_t count;
} shared[MAX_SHARED];

/* A pixmap as allocated by fbCreatePixmap(), plus the xf86-qubes-common private */
struct test_pixmap {
    PixmapRec pixmap;
    struct xf86_qubes_pixmap *qubes_priv;
    void *bits;
};

static int failures;

void input_lock(void)
{
}

void input_unlock(void)
{
}

ScrnInfoPtr xf86ScreenToScrn(ScreenPtr pScreen)
{
    if (pScreen != &test_screen)
        abort();
    return &test_scrn;
}

void xf86DrvMsg(int scrnIndex, MessageType type, const char *format, ...)
{
    va_list args;

    (void)scrnIndex;
    (void)type;
    printf("  (driver) ");
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
}

PixmapPtr fbCreatePixmap(ScreenPtr pScreen, int width, int height, int depth,
                         unsigned usage_hint)
{
    struct test_pixmap *p = calloc(1, sizeof(*p));
    int stride = PixmapBytePad(width, depth);

    if (p == NULL)
        abort();
    if (width > 0 && height > 0) {
        /* AllocatePixmap() zeroes the pixel data too */
        p->bits = calloc(height, stride);
        if (p->bits == NULL)
            abort();
    }
    p->pixmap.drawable.type = DRAWABLE_PIXMAP;
    p->pixmap.drawable.pScreen = pScreen;
    p->pixmap.drawable.depth = depth;
    p->pixmap.drawable.bitsPerPixel = BitsPerPixel(depth);
    p->pixmap.drawable.width = width;
    p->pixmap.drawable.height = height;
    p->pixmap.devKind = stride;
    p->pixmap.devPrivate.ptr = p->bits;
    p->pixmap.refcnt = 1;
    p->pixmap.usage_hint = usage_hint;
    st.fb_create++;
    return &p->pixmap;
}

Bool fbDestroyPixmap(PixmapPtr pPixmap)
{
    struct test_pixmap *p = (struct test_pixmap *)pPixmap;

    if (--pPixmap->refcnt)
        return TRUE;
    free(p->bits);
    free(p);
    st.fb_destroy++;
    return TRUE;
}

static Bool test_modify_pixmap_header(PixmapPtr pPixmap, int width, int height,
                                      int depth, int bitsPerPixel, int devKind,
                                      void *pPixData)
{
    pPixmap->drawable.width = width;
    pPixmap->drawable.height = height;
    pPixmap->drawable.depth = depth;
    pPixmap->drawable.bitsPerPixel = bitsPerPixel;
    pPixmap->devKind = devKind;
    pPixmap->devPrivate.ptr = pPixData;
    return TRUE;
}

void xf86_qubes_pixmap_set_private(PixmapPtr pixmap,
                                   struct xf86_qubes_pixmap *priv)
{
    ((struct test_pixmap *)pixmap)->qubes_priv = priv;
}

struct xf86_qubes_pixmap *xf86_qubes_pixmap_get_private(PixmapPtr pixmap)
{
    return ((struct test_pixmap *)pixmap)->qubes_priv;
}

void *xengntshr_share_pages(xengntshr_handle *xgs, uint32_t domid, int count,
                            uint32_t *refs, int writable)
{
    void *addr;
    int i;

    st.share_calls++;
    if (xgs != (xengntshr_handle *)&test_xgs || domid != TEST_GUI_DOMID ||
        count <= 0 || writable != 0) {
        printf("unexpected arguments of xengntshr_share_pages()\n");
        abort();
    }
    if (st.fail_share)
        return NULL;
    for (i = 0; i < MAX_SHARED && shared[i].addr != NULL; i++)
        ;
    if (i == MAX_SHARED)
        abort();
    addr = aligned_alloc(TEST_PAGE_SIZE, (size_t)count * TEST_PAGE_SIZE);
    if (addr == NULL)
        abort();
    /* gntalloc maps zeroed pages */
    memset(addr, 0, (size_t)count * TEST_PAGE_SIZE);
    for (int j = 0; j < count; j++)
        refs[j] = 1000 + j;
    shared[i].addr = addr;
    shared[i].count = count;
    st.live_pages += count;
    return addr;
}

int xengntshr_unshare(xengntshr_handle *xgs, void *start_address,
                      uint32_t count)
{
    int i;

    st.unshare_calls++;
    if (xgs != (xengntshr_handle *)&test_xgs)
        abort();
    for (i = 0; i < MAX_SHARED; i++)
        if (shared[i].addr != NULL && shared[i].addr == start_address)
            break;
    if (i == MAX_SHARED || shared[i].count != count) {
        printf("xengntshr_unshare() of pages that are not shared\n");
        abort();
    }
    free(start_address);
    shared[i].addr = NULL;
    st.live_pages -= count;
    return 0;
}

static int log2_int(int n)
{
    int r = 0;

    while ((1 << r) < n)
        r++;
    return r;
}

/* Pixmap formats of the dummy screen, set up as the X server does */
static void init_padding_info(void)
{
    static const struct {
        int depth, bpp;
    } formats[] = { { 1, 1 }, { 8, 8 }, { 24, 32 }, { 32, 32 } };

    for (size_t i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
        PaddingInfo *info = &PixmapWidthPaddingInfo[formats[i].depth];
        int pixels_per_pad = BITMAP_SCANLINE_PAD / formats[i].bpp;

        info->padRoundUp = pixels_per_pad - 1;
        info->padPixelsLog2 = log2_int(pixels_per_pad);
        info->padBytesLog2 = log2_int(BITMAP_SCANLINE_PAD / 8);
        info->notPower2 = 0;
        info->bytesPerPixel = 0;
        info->bitsPerPixel = formats[i].bpp;
    }
}

static void init_screen(void)
{
    test_dummy.xgs = (xengntshr_handle *)&test_xgs;
    test_dummy.gui_domid = TEST_GUI_DOMID;
    test_scrn.driverPrivate = &test_dummy;
    test_screen.ModifyPixmapHeader = test_modify_pixmap_header;
    /* the hook fbScreenInit() installs */
    test_screen.DestroyPixmap = fbDestroyPixmap;
    test_init_screen(&test_screen, &test_scrn);
}

#define CHECK(cond, ...)                                                \
    do {                                                                \
        if (!(cond)) {                                                  \
            printf("FAIL: %s: ", name);                                 \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
            failures++;                                                 \
            ok = 0;                                                     \
        }                                                               \
    } while (0)

static void test_pixmap(const char *name, unsigned hint, int width, int height,
                        int depth, int granted)
{
    int ok = 1;
    PixmapPtr pixmap;
    struct xf86_qubes_pixmap *priv;
    size_t stride = PixmapBytePad(width, depth);
    size_t pages = (stride * height + TEST_PAGE_SIZE - 1) / TEST_PAGE_SIZE;

    memset(&st, 0, sizeof(st));
    pixmap = test_screen.CreatePixmap(&test_screen, width, height, depth, hint);
    if (pixmap == NULL) {
        CHECK(0, "CreatePixmap() failed");
        return;
    }
    CHECK(pixmap->drawable.width == width &&
          pixmap->drawable.height == height &&
          pixmap->drawable.depth == depth, "wrong size or depth");
    CHECK(st.share_calls == granted,
          "grant pages allocated %d time(s), expected %d",
          st.share_calls, granted);
    priv = xf86_qubes_pixmap_get_private(pixmap);
    if (granted)
        CHECK(priv != NULL && priv->pages == pages &&
              st.live_pages == (long)pages &&
              (void *)priv->data == pixmap->devPrivate.ptr,
              "pixel data is not in %zu shared grant pages", pages);
    else
        CHECK(priv == NULL && st.live_pages == 0,
              "%ld grant pages shared with the GUI domain", st.live_pages);
    if (width > 0 && height > 0) {
        CHECK(pixmap->devPrivate.ptr != NULL &&
              (size_t)pixmap->devKind >= stride, "no pixel data");
        /* write all pixel data, AddressSanitizer checks the size */
        if (pixmap->devPrivate.ptr != NULL)
            memset(pixmap->devPrivate.ptr, 0xa5,
                   (size_t)pixmap->devKind * height);
    }
    test_screen.DestroyPixmap(pixmap);
    CHECK(st.unshare_calls == granted,
          "grant pages released %d time(s), expected %d",
          st.unshare_calls, granted);
    CHECK(st.live_pages == 0, "%ld grant pages left after DestroyPixmap()",
          st.live_pages);
    CHECK(st.fb_create == st.fb_destroy, "pixmap not freed");
    if (ok)
        printf("ok: %s\n", name);
}

static void test_grant_failure(void)
{
    const char *name = "window backing pixmap, grant allocation fails";
    int ok = 1;
    PixmapPtr pixmap;

    memset(&st, 0, sizeof(st));
    st.fail_share = 1;
    pixmap = test_screen.CreatePixmap(&test_screen, 64, 64, 24,
                                      CREATE_PIXMAP_USAGE_BACKING_PIXMAP);
    CHECK(pixmap == NULL, "CreatePixmap() did not fail");
    if (pixmap != NULL)
        test_screen.DestroyPixmap(pixmap);
    CHECK(st.share_calls == 1 && st.fb_create == st.fb_destroy,
          "pixmap not freed");
    if (ok)
        printf("ok: %s\n", name);
}

static const struct {
    const char *name;
    unsigned hint;
    int width, height, depth;
    int granted;
} cases[] = {
    { "client pixmap (for example a GTK frame)", 0, 1280, 720, 24, 0 },
    { "client bitmap", 0, 33, 7, 1, 0 },
    { "scratch pixmap", CREATE_PIXMAP_USAGE_SCRATCH, 64, 64, 24, 0 },
    { "glyph picture", CREATE_PIXMAP_USAGE_GLYPH_PICTURE, 12, 16, 8, 0 },
    { "shared pixmap", CREATE_PIXMAP_USAGE_SHARED, 256, 256, 24, 0 },
    { "window backing pixmap", CREATE_PIXMAP_USAGE_BACKING_PIXMAP,
      520, 340, 24, 1 },
    { "ARGB window backing pixmap", CREATE_PIXMAP_USAGE_BACKING_PIXMAP,
      300, 220, 32, 1 },
    { "empty pixmap", CREATE_PIXMAP_USAGE_BACKING_PIXMAP, 0, 0, 24, 0 },
};

int main(void)
{
    init_padding_info();
    init_screen();
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        test_pixmap(cases[i].name, cases[i].hint, cases[i].width,
                    cases[i].height, cases[i].depth, cases[i].granted);
    test_grant_failure();
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("all tests passed\n");
    return 0;
}
