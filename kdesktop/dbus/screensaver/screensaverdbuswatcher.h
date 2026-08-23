/*
 * screensaverdbuswatcher.h
 *
 * Copyright (C) 2026 Sebastião Guerra
 * Based on the D-Bus ScreenSaver implementation by Emanoil Kotsev.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2
 * as published by the Free Software Foundation.
 */

#ifndef KDESKTOP_SCREENSAVERDBUSWATCHER_H_
#define KDESKTOP_SCREENSAVERDBUSWATCHER_H_

#include <tqobject.h>
#include <tqdbusconnection.h>

class TQT_DBusMessage;
class TQT_DBusProxy;
class ScreenSaverInterfaceImpl;
class SaverEngine;


class ScreenSaverDBusWatcher : public TQObject
{
    TQ_OBJECT

public:
    ScreenSaverDBusWatcher(
            ScreenSaverInterfaceImpl *owner,
            TQT_DBusConnection &connection,
            SaverEngine &saverEngine);

    virtual ~ScreenSaverDBusWatcher();

private slots:
    void handleDBusSignal(const TQT_DBusMessage &message);
    void handleActiveChanged(bool active);

private:
    ScreenSaverInterfaceImpl *m_owner;
    TQT_DBusProxy *m_proxy;
};

#endif
