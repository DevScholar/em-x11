#ifndef _XRANDR_H_
#define _XRANDR_H_

#include <X11/extensions/randr.h>

/* Stub-level RandR: enough for a window manager to subscribe to screen
 * size changes and to read the new size out of the event. Mode, output
 * and CRTC queries are not implemented. */

typedef struct {
    int type;
    unsigned long serial;
    Bool send_event;
    Display *display;
    Window window;
    Window root;
    Time timestamp;
    Time config_timestamp;
    SizeID size_index;
    Rotation rotation;
    int width;
    int height;
} XRRScreenChangeNotifyEvent;

Bool XRRQueryExtension(Display *dpy, int *event_base, int *error_base);
Status XRRQueryVersion(Display *dpy, int *major, int *minor);
void XRRSelectInput(Display *dpy, Window window, int mask);
void XRRUpdateConfiguration(XEvent *event);

#endif /* _XRANDR_H_ */
