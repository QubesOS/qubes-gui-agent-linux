/*
 * The driver, built into the unit test so the test can reach its static
 * functions.  The definitions below replace the config.h of the regular build.
 */
#include "xorg-server.h"
#define PACKAGE_VERSION_MAJOR 0
#define PACKAGE_VERSION_MINOR 0
#define PACKAGE_VERSION_PATCHLEVEL 0

#include "../src/dummy_driver.c"

#include "driver.h"

void test_init_screen(ScreenPtr pScreen, ScrnInfoPtr pScrn)
{
    DUMMYPtr dPtr = DUMMYPTR(pScrn);

    DUMMYScrn = pScrn;
    pScreen->CreatePixmap = qubes_create_pixmap;
    dPtr->DestroyPixmap = pScreen->DestroyPixmap;
    pScreen->DestroyPixmap = qubes_destroy_pixmap;
}
