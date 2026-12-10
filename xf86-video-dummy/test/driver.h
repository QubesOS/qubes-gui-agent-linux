/* Parts of dummy_driver.c made available to the unit test by driver.c */

#ifndef DUMMY_DRIVER_TEST_H
#define DUMMY_DRIVER_TEST_H

/* Install the pixmap hooks of the driver like DUMMYScreenInit() does. */
void test_init_screen(ScreenPtr pScreen, ScrnInfoPtr pScrn);

#endif
