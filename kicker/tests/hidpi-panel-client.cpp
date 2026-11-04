/* Copyright (C) 2026 Trinity Desktop Project */
#include <tqapplication.h>
#include <tqwidget.h>
#include <tqpixmap.h>
#include <tqcolor.h>
#include <tqtimer.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <vector>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../konsole/tests/hidpi_private_runner_guard.h"

static void appendIcon(std::vector<unsigned long>& data, unsigned int size, unsigned long color)
{
    data.push_back(size);
    data.push_back(size);
    data.insert(data.end(), size * size, color);
}

int main(int argc, char **argv)
{
    if (!tdeHidpiPrivateRunnerIsActive()) {
        fprintf(stderr, "fixture must be launched by run-private-desktop\n");
        return 86;
    }
    int windowCount = argc > 1 ? atoi(argv[1]) : 4;
    bool largePreview = argc > 2 && !strcmp(argv[2], "large");
    if (windowCount < 1 || windowCount > 8) return 2;
    printf("pre-app factor %.2f dimension %d\n", TQApplication::uiScaleFactor(),
           TQApplication::scaleUiDimension(16));
    TQApplication app(argc, argv);
    printf("post-app factor %.2f dimension %d\n", TQApplication::uiScaleFactor(),
           TQApplication::scaleUiDimension(16));
    TQWidget *windows[8];
    const unsigned long colors[8] = { 0xffff2020UL, 0xff20d020UL,
                                      0xff2020ffUL, 0xffe0b020UL,
                                      0xffd020d0UL, 0xff20d0d0UL,
                                      0xffa0a020UL, 0xffe08020UL };
    Display *display = XOpenDisplay(0);
    if (!display) return 3;
    Atom iconAtom = XInternAtom(display, "_NET_WM_ICON", False);
    for (int i = 0; i < windowCount; ++i) {
        windows[i] = new TQWidget;
        windows[i]->setCaption(TQString("HiDPI Task Test %1").arg(i + 1));
        TQPixmap icon(16, 16);
        icon.fill(TQColor((colors[i] >> 16) & 255, (colors[i] >> 8) & 255, colors[i] & 255));
        windows[i]->setIcon(icon);
        windows[i]->resize(largePreview ? 1200 : 240,
                           largePreview ? 760 : 120);
        windows[i]->move(largePreview ? 0 : 30 + i * 260,
                         largePreview ? 0 : 40 + i * 60);
        std::vector<unsigned long> data;
        appendIcon(data, 16, colors[i]);
        appendIcon(data, 32, colors[i]);
        XChangeProperty(display, windows[i]->winId(), iconAtom, XA_CARDINAL, 32,
                        PropModeReplace, reinterpret_cast<unsigned char*>(&data[0]),
                        data.size());
        windows[i]->show();
    }
    XFlush(display);
    XCloseDisplay(display);
    TQTimer::singleShot(8000, &app, TQ_SLOT(quit()));
    return app.exec();
}
