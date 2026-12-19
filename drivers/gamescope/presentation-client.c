/* Display distinct RGB quadrants and ask Gamescope to read back its composited image. */
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

int main(void)
{
    Display *display = XOpenDisplay(NULL);
    if (!display) return 1;
    int screen = DefaultScreen(display);
    Window root = RootWindow(display, screen);
    Window window = XCreateSimpleWindow(display, root, 0, 0, 320, 240, 0, 0, 0);
    GC gc = XCreateGC(display, window, 0, NULL);
    Atom game = XInternAtom(display, "STEAM_GAME", False);
    unsigned long appid = 761;
    XChangeProperty(display, window, game, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&appid, 1);
    XStoreName(display, window, "Command hardware composition check");
    XMapRaised(display, window);
    unsigned long pixels[4];
    const char *colors[4] = {"#ff0000", "#00ff00", "#0000ff", "#ffffff"};
    for (int i = 0; i < 4; i++) {
        XColor exact, value;
        if (!XAllocNamedColor(display, DefaultColormap(display, screen), colors[i], &value, &exact))
            return 2;
        pixels[i] = value.pixel;
    }
    for (int frame = 0; frame < 160; frame++) {
        for (int i = 0; i < 4; i++) {
            XSetForeground(display, gc, pixels[i]);
            XFillRectangle(display, window, gc, (i & 1) * 160, (i >> 1) * 120, 160, 120);
        }
        if (frame == 80) {
            unsigned long type = 4;
            Atom request = XInternAtom(display, "GAMESCOPECTRL_REQUEST_SCREENSHOT", False);
            XChangeProperty(display, root, request, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&type, 1);
        }
        XSync(display, False);
        struct timespec nap = {.tv_nsec = 16666667};
        nanosleep(&nap, NULL);
    }
    printf("X11 client submitted 160 RGB quadrant updates and requested a Gamescope capture.\n");
    XCloseDisplay(display);
    return 0;
}
