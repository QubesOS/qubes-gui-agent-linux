/*
 * Verify clipboard target validation in process_xevent_selection_req().
 * Requester-side properties are read back with XGetWindowProperty().
 */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>

int vmside_main(int argc, char **argv);
#define main vmside_main
#include "../vmside.c"
#undef main

static size_t convert(Display *dpy, Ghandles *g, Window w, Atom prop,
        Atom target, Atom *type, unsigned char **data)
{
    XSelectionRequestEvent req;
    int format;
    unsigned long nitems, after;

    memset(&req, 0, sizeof(req));
    req.type = SelectionRequest;
    req.display = dpy;
    req.requestor = w;
    req.selection = g->clipboard;
    req.target = target;
    req.property = prop;
    req.time = CurrentTime;
    process_xevent_selection_req(g, &req);
    *data = NULL;
    assert(XGetWindowProperty(dpy, w, prop, 0, 1024, True, AnyPropertyType,
               type, &format, &nitems, &after, data) == Success);
    return nitems;
}

static void check_rejected(Display *dpy, Ghandles *g, Window w, Atom prop,
        const char *text)
{
    Atom targets[] = { XA_STRING, g->utf8_string_atom, g->compound_text };
    unsigned char *data;
    Atom type;
    size_t t, len;

    g->clipboard_data = (unsigned char *)text;
    for (t = 0; t < sizeof(targets) / sizeof(targets[0]); t++) {
        len = convert(dpy, g, w, prop, targets[t], &type, &data);
        assert(type == targets[t]);
        assert(len == 0);
        if (data)
            XFree(data);
    }
}

static void check_utf8(Display *dpy, Ghandles *g, Window w, Atom prop,
        const char *text)
{
    unsigned char *data;
    Atom type;
    size_t len;

    g->clipboard_data = (unsigned char *)text;
    len = convert(dpy, g, w, prop, g->utf8_string_atom, &type, &data);
    assert(type == g->utf8_string_atom);
    assert(len == strlen(text) && memcmp(data, text, len) == 0);
    XFree(data);
}

static void check_decoded(Display *dpy, Ghandles *g, Window w, Atom prop,
        const char *text, const char *expected)
{
    Atom targets[] = { XA_STRING, g->compound_text };
    XTextProperty tp;
    unsigned char *data, *p;
    char **list = NULL;
    int count = 0;
    Atom type;
    size_t t, len;

    g->clipboard_data = (unsigned char *)text;
    for (t = 0; t < sizeof(targets) / sizeof(targets[0]); t++) {
        len = convert(dpy, g, w, prop, targets[t], &type, &data);
        assert(type == targets[t] && len > 0);
        tp.value = data;
        tp.encoding = targets[t];
        tp.format = 8;
        tp.nitems = len;
        assert(Xutf8TextPropertyToTextList(dpy, &tp, &list, &count) >= 0);
        assert(count == 1);
        for (p = (unsigned char *)list[0]; *p; p++) {
            assert(*p != 0x1B);
            assert(!(*p == 0xC2 && p[1] >= 0x80 && p[1] <= 0x9F));
        }
        if (expected != NULL)
            assert(strcmp(list[0], expected) == 0);
        XFreeStringList(list);
        XFree(data);
    }
}

int main(void)
{
    static const struct {
        const char *text;
        bool valid;
    } cases[] = {
        { "Hello \303\251\360\237\230\200", true },
        { "\364\200\200\200", true },
        { "\364\217\277\277", true },
        { "\364\220\200\200", false },
        { "\302\240", true },
        { "\302\200", false },
        { "\302\237", false },
        { "\302", false },
        { "A\r\nB", true },
        { "A\033B", false },
        { "A\rB", false },
        { "A\302\233B", false },
        { "A\302\235B", false },
        { "A\303\233201~id", true },
    };
    Ghandles g;
    Display *dpy;
    Window w;
    Atom prop;
    size_t i;

    dpy = XOpenDisplay(NULL);
    assert(dpy != NULL);
    memset(&g, 0, sizeof(g));
    g.display = dpy;
    g.clipboard = XInternAtom(dpy, "CLIPBOARD", False);
    g.utf8_string_atom = XInternAtom(dpy, "UTF8_STRING", False);
    g.compound_text = XInternAtom(dpy, "COMPOUND_TEXT", False);
    prop = XInternAtom(dpy, "QUBES_TEST", False);
    w = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, 10, 10,
            0, 0, 0);

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        assert(is_valid_clipboard_string_from_vm(
                    (unsigned char *)cases[i].text) == cases[i].valid);
        if (!cases[i].valid) {
            check_rejected(dpy, &g, w, prop, cases[i].text);
            continue;
        }
        check_utf8(dpy, &g, w, prop, cases[i].text);
        check_decoded(dpy, &g, w, prop, cases[i].text, NULL);
    }
    check_decoded(dpy, &g, w, prop, "A\303\233201~id", "A\303\233201~id");

    XDestroyWindow(dpy, w);
    XCloseDisplay(dpy);
    puts("clipboard selection validation: PASS");
    return 0;
}
