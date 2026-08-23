/*
 * screensaverdbuswatcher.cpp
 *
 * Copyright (C) 2026 Sebastião Guerra
 * Based on the D-Bus ScreenSaver implementation by Emanoil Kotsev.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2
 * as published by the Free Software Foundation.
 */

#include "screensaverdbuswatcher.h"
#include "screensaverInterfaceImpl.h"
#include "lockeng.h"

#include <tqdbusproxy.h>


ScreenSaverDBusWatcher::ScreenSaverDBusWatcher(
        ScreenSaverInterfaceImpl *owner,
        TQT_DBusConnection &connection,
        SaverEngine &saverEngine) :
        m_owner(owner),
        m_proxy(nullptr)
{
    m_proxy = new TQT_DBusProxy(
            "org.freedesktop.DBus",
            "/org/freedesktop/DBus",
            "org.freedesktop.DBus",
            connection);

    TQObject::connect(
            m_proxy,
            TQ_SIGNAL(dbusSignal(const TQT_DBusMessage&)),
            this,
            TQ_SLOT(handleDBusSignal(const TQT_DBusMessage&)));

    TQObject::connect(
            &saverEngine,
            TQ_SIGNAL(activeChanged(bool)),
            this,
            TQ_SLOT(handleActiveChanged(bool)));
}


ScreenSaverDBusWatcher::~ScreenSaverDBusWatcher()
{
    delete m_proxy;
    m_proxy = nullptr;
}


void ScreenSaverDBusWatcher::handleDBusSignal(
        const TQT_DBusMessage &message)
{
    if (m_owner)
        m_owner->handleDBusSignal(message);
}

void ScreenSaverDBusWatcher::handleActiveChanged(
        bool active)
{
    if (m_owner)
        m_owner->notifyActiveChanged(active);
}


#include "screensaverdbuswatcher.moc"
