/*
 * dbusscreensaverservice.h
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
#ifndef KDESKTOP_DBUSSCREENSAVERSERVICE_H_
#define KDESKTOP_DBUSSCREENSAVERSERVICE_H_

#include <tqmap.h>
#include <tqdbusconnection.h>

#include "screensaverNode.h"
#include "dbusbaseNode.h"
#include "screensaverInterfaceImpl.h"

class SaverEngine;

class ScreenSaverService: public org::freedesktop::ScreenSaverNode
{
    friend class TDEDbusScreenSaver;

public:
    ScreenSaverService(
            TQT_DBusConnection&,
            ScreenSaverInterfaceImpl*,
            const TQString&);
    virtual ~ScreenSaverService();

protected:
    virtual TQT_DBusObjectBase* createInterface(const TQString&);
    ScreenSaverInterfaceImpl *screenSaverInterface;

private:
    TQMap<TQString, TQT_DBusObjectBase*> m_interfaces;
    TQT_DBusConnection m_connection;
};

class RootNodeService: public DBusBaseNode
{
public:
    RootNodeService(TQT_DBusConnection&);
    virtual ~RootNodeService();
protected:
    virtual TQT_DBusObjectBase* createInterface(const TQString&);
private:
    TQMap<TQString, TQT_DBusObjectBase*> m_interfaces;
    TQT_DBusConnection m_connection;
};

class OrgNodeService: public DBusBaseNode
{
public:
    OrgNodeService(TQT_DBusConnection&);
    virtual ~OrgNodeService();
protected:
    virtual TQT_DBusObjectBase* createInterface(const TQString&);
private:
    TQMap<TQString, TQT_DBusObjectBase*> m_interfaces;
    TQT_DBusConnection m_connection;
};

class FreeDesktopNodeService: public DBusBaseNode
{
public:
    FreeDesktopNodeService(TQT_DBusConnection&);
    virtual ~FreeDesktopNodeService();
protected:
    virtual TQT_DBusObjectBase* createInterface(const TQString&);
private:
    TQMap<TQString, TQT_DBusObjectBase*> m_interfaces;
    TQT_DBusConnection m_connection;
};

class TDEDbusScreenSaver
{

public:
    TDEDbusScreenSaver(SaverEngine&);
    virtual ~TDEDbusScreenSaver();

    /*!
     * Return whether the org.freedesktop.ScreenSaver service is available.
     * \return boolean with the state of the D-Bus service
     * \retval true if the session bus is connected and the service is available
     * \retval false otherwise
     */
    bool isServiceAvailable() const;

private:
    /*!
     * Configure the D-Bus object tree and acquire the well-known service name.
     * \return boolean with the result of the operation
     * \retval true if the service was successfully configured
     * \retval false otherwise
     */
    bool configureService();

    /*!
     * Destroy the registered D-Bus object tree and reset service state.
     * The shared session bus connection is not closed here.
     */
    void unconfigureService();

private:
    SaverEngine &m_saverEngine;
    TQT_DBusConnection m_connection;
    bool m_serviceAvailable;

    RootNodeService *rootService;
    OrgNodeService   *orgService;
    FreeDesktopNodeService *freeDesktopNodeService;

    ScreenSaverInterfaceImpl *screenSaverInterface;
    ScreenSaverInterfaceImpl *legacyScreenSaverInterface;
    ScreenSaverService *screenSaverService;
    ScreenSaverService *legacyScreenSaverService;

};

#endif /* KDESKTOP_DBUSSCREENSAVERSERVICE_H_ */
