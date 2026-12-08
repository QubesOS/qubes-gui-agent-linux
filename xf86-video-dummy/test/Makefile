# Unit test of the pixmap allocation of the dummyqbs video driver.
#
# The driver source is built into the test together with stubs of the X server
# and libxengnttab functions it uses, so neither an X server nor Xen is needed:
#
#   make -C xf86-video-dummy/test check

CC ?= gcc
XORG_SERVER_CFLAGS ?= $(shell pkg-config --cflags xorg-server)
SANITIZE ?= -fsanitize=address,undefined -fno-sanitize-recover=all

# The X server SDK headers are not clean with -Wextra (unused parameters of
# inline functions), so include them as system headers.
SDK_CFLAGS = $(patsubst -I%,-isystem %,$(XORG_SERVER_CFLAGS))
COMMON_CFLAGS = -g -O1 -I../../include $(SDK_CFLAGS) $(SANITIZE) $(CFLAGS)

check: test-pixmap-grants
	./test-pixmap-grants

# The driver is built with the warnings of its regular build.
# dummy_driver.c is unmodified driver code: gcc >= 16 warns that Base in DUMMYAdjustFrame() is set but not used
driver.o: driver.c driver.h ../src/dummy_driver.c ../src/dummy.h
	$(CC) -c -o $@ -Wall -Werror -Wno-error=unused-but-set-variable $(COMMON_CFLAGS) $<

list.o: ../../gui-agent/list.c ../../include/list.h
	$(CC) -c -o $@ -Wall -Wextra -Werror $(COMMON_CFLAGS) $<

test-pixmap-grants.o: test-pixmap-grants.c driver.h ../src/dummy.h
	$(CC) -c -o $@ -Wall -Wextra -Werror $(COMMON_CFLAGS) $<

stubs.o: stubs.c
	$(CC) -c -o $@ -Wall -Wextra -Werror $(COMMON_CFLAGS) $<

test-pixmap-grants: test-pixmap-grants.o driver.o stubs.o list.o
	$(CC) -o $@ $(SANITIZE) $^ $(LDFLAGS)

clean:
	rm -f *.o test-pixmap-grants

.PHONY: check clean
