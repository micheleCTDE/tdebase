/*
 * dbusscreensaverservice.cpp
 *
 *  (C) 2024 Emanoil Kotsev
 *  deloptes (AT) gmail.com
 *  (C) 2026 Sebastião Guerra
 *
 * tdebase Copyright (C) 2009 tdebase development team
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2
 * as published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111-1307 USA
 */

#include <tdelocale.h>
#include <tqdbusobjectpath.h>

#include "dbusscreensaverservice.h"

RootNodeService::RootNodeService(TQT_DBusConnection &connection) :
        DBusBaseNode(), m_connection(connection)
{
    addChildNode("org");
    addChildNode("ScreenSaver");
    registerObject(m_connection, "/");
}

RootNodeService::~RootNodeService()
{
}

TQT_DBusObjectBase* RootNodeService::createInterface(const TQString &interfaceName)
{
    return (TQT_DBusObjectBase*) m_interfaces[interfaceName];
}

OrgNodeService::OrgNodeService(TQT_DBusConnection &connection) :
        DBusBaseNode(), m_connection(connection)
{
    addChildNode("freedesktop");
    registerObject(m_connection, "/org");
}

OrgNodeService::~OrgNodeService()
{
}

TQT_DBusObjectBase* OrgNodeService::createInterface(const TQString &interfaceName)
{
    return (TQT_DBusObjectBase*) m_interfaces[interfaceName];
}

FreeDesktopNodeService::FreeDesktopNodeService(TQT_DBusConnection &connection) :
        DBusBaseNode(), m_connection(connection)
{
    addChildNode("ScreenSaver");
    registerObject(m_connection, "/org/freedesktop");
}

FreeDesktopNodeService::~FreeDesktopNodeService()
{
}

TQT_DBusObjectBase* FreeDesktopNodeService::createInterface(const TQString &interfaceName)
{
    return (TQT_DBusObjectBase*) m_interfaces[interfaceName];
}

ScreenSaverService::ScreenSaverService(
        TQT_DBusConnection &conn,
        ScreenSaverInterfaceImpl *interfaceImpl,
        const TQString &path) :
        org::freedesktop::ScreenSaverNode(),
        screenSaverInterface(interfaceImpl),
        m_connection(conn)
{
    m_interfaces.insert(
            "org.freedesktop.DBus.Introspectable",
            this);

    m_interfaces.insert(
            "org.freedesktop.ScreenSaver",
            screenSaverInterface);

    registerObject(m_connection, path);
}

ScreenSaverService::~ScreenSaverService()
{
}

TQT_DBusObjectBase* ScreenSaverService::createInterface(const TQString &interfaceName)
{
    return (TQT_DBusObjectBase*) m_interfaces[interfaceName];
}

TDEDbusScreenSaver::TDEDbusScreenSaver(
        SaverEngine &saverEngine) :
        m_saverEngine(saverEngine),
        m_serviceAvailable(false),
        rootService(nullptr),
        orgService(nullptr),
        freeDesktopNodeService(nullptr),
        screenSaverInterface(nullptr),
        legacyScreenSaverInterface(nullptr),
        screenSaverService(nullptr),
        legacyScreenSaverService(nullptr)
{
    m_serviceAvailable = configureService();

    if (!m_serviceAvailable)
    {
        tqWarning("Failed to configure org.freedesktop.ScreenSaver service");
    }
}

TDEDbusScreenSaver::~TDEDbusScreenSaver()
{
    unconfigureService();
}

bool TDEDbusScreenSaver::isServiceAvailable() const
{
    return m_serviceAvailable && m_connection.isConnected();
}

bool TDEDbusScreenSaver::configureService()
{
    /*
     * Use the standard session bus connection.  This follows the
     * current dbus-1-tqt service pattern and avoids maintaining an
     * unnecessary private named connection.
     */
    m_connection = TQT_DBusConnection::sessionBus();

    if (!m_connection.isConnected())
    {
        tqWarning("Failed to connect to the D-Bus session bus: %s",
                  m_connection.lastError().message().local8Bit().data());
        return false;
    }

    /*
     * Acquire the well-known name before registering the object tree.
     * A connection can be valid even when this operation fails, so
     * connection state alone must not be used as service status.
     */
    if (!m_connection.requestName(DBUS_SCREENSAVER_SERVICE_NAME))
    {
        tqWarning("Failed to acquire D-Bus name '%s': %s",
                  DBUS_SCREENSAVER_SERVICE_NAME,
                  m_connection.lastError().message().local8Bit().data());
        return false;
    }

    rootService = new RootNodeService(m_connection);
    orgService = new OrgNodeService(m_connection);
    freeDesktopNodeService = new FreeDesktopNodeService(m_connection);

    /*
     * Generated ScreenSaverNode instances own and delete the interface
     * returned by createInterface().  Therefore each object path needs
     * its own interface object.
     *
     * The legacy interface delegates all calls to the primary modern
     * interface, preserving one cookie namespace, one D-Bus watcher and
     * one inhibition state across both paths.
     */
    screenSaverInterface =
            new ScreenSaverInterfaceImpl(
                    m_connection,
                    m_saverEngine);

    screenSaverService =
            new ScreenSaverService(
                    m_connection,
                    screenSaverInterface,
                    TQString(DBUS_SCREENSAVER_SERVICE_PATH));

    legacyScreenSaverInterface =
            new ScreenSaverInterfaceImpl(
                    m_connection,
                    *screenSaverInterface);

    legacyScreenSaverService =
            new ScreenSaverService(
                    m_connection,
                    legacyScreenSaverInterface,
                    TQString(DBUS_SCREENSAVER_LEGACY_PATH));

    return true;
}

void TDEDbusScreenSaver::unconfigureService()
{
    if (screenSaverInterface)
        screenSaverInterface->restoreState();

    if (legacyScreenSaverService)
    {
        /*
         * ScreenSaverNode owns its interface and deletes it from the
         * generated node destructor.
         */
        delete legacyScreenSaverService;
        legacyScreenSaverService = nullptr;
        legacyScreenSaverInterface = nullptr;
    }

    if (screenSaverService)
    {
        /*
         * The primary interface is owned by the modern node as well.
         */
        delete screenSaverService;
        screenSaverService = nullptr;
        screenSaverInterface = nullptr;
    }

    if (freeDesktopNodeService)
    {
        delete freeDesktopNodeService;
        freeDesktopNodeService = nullptr;
    }

    if (orgService)
    {
        delete orgService;
        orgService = nullptr;
    }

    if (rootService)
    {
        delete rootService;
        rootService = nullptr;
    }

    m_serviceAvailable = false;
}
