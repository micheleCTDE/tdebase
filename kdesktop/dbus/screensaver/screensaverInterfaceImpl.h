/*
 * screensaverInterfaceImpl.h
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
#ifndef KDESKTOP_SCREENSAVERINTERFACEIMPL_H_
#define KDESKTOP_SCREENSAVERINTERFACEIMPL_H_

#include <dcopref.h>
#include <tqmap.h>
#include <tqdbusconnection.h>

#include "screensaverInterface.h"

class ScreenSaverDBusWatcher;
class SaverEngine;

#define DBUS_SCREENSAVER_SERVICE_NAME "org.freedesktop.ScreenSaver"
#define DBUS_SCREENSAVER_SERVICE_PATH "/org/freedesktop/ScreenSaver"
#define DBUS_SCREENSAVER_LEGACY_PATH  "/ScreenSaver"

class ScreenSaverInterfaceImpl : public org::freedesktop::ScreenSaverInterface
{
    /**
     *
     * Idle inhibition is achieved by the application calling an Inhibit method on a well-known D-Bus name.
     *
     * Inhibition will stop when the UnInhibit method is called, or the application disconnects from the
     * D-Bus session bus (which usually happens upon exit).
     * Implementations of this well-known bus name must have an object /org/freedesktop/ScreenSaver which
     * implements the org.freedesktop.ScreenSaver interface.
     *
     * https://specifications.freedesktop.org/idle-inhibit-spec/latest/ch03.html
     */

public:
    ScreenSaverInterfaceImpl(TQT_DBusConnection&, SaverEngine&);
    ScreenSaverInterfaceImpl(
            TQT_DBusConnection&,
            ScreenSaverInterfaceImpl&);
    virtual ~ScreenSaverInterfaceImpl();

    void restoreState();

protected:
    /**
     *  Name:           GetActive
     *  Args:           (none)
     *  Returns:        DBUS_TYPE_BOOLEAN
     *  Descriptions:   Returns the value of the current state of activity.
     *                  See setActive().
     *
     */
    virtual bool GetActive(bool& retval, TQT_DBusError& error);

    /**
     * void Lock()
     *       This method gets called when the service daemon
     *       locks the screen
     */
    virtual bool Lock(TQT_DBusError& error);

    /**
     * Name:           SetActive
     * Args:           DBUS_TYPE_BOOLEAN state
     *                  state:  TRUE to request activation,
     *                          FALSE to request deactivation
     * Returns:        DBUS_TYPE_BOOLEAN
     *                  TRUE if the request was accepted.
     * Description:    Request a change in the state of the screensaver.
     *                 Set to TRUE to request that the screensaver activate.
     *                 Active means that the screensaver has blanked the
     *                 screen and may run a graphical theme.  This does
     *                 not necessary mean that the screen is locked.
     *
     */
    virtual bool SetActive(bool& retval, bool e, TQT_DBusError& error);

    /**
     *
     *  Name:           Inhibit
     *  Args:           DBUS_TYPE_STRING "application-name"
     *                      A unique identifier for the application, usually a reverse domain
     *                      (such as 'org.freedesktop.example').
     *                  DBUS_TYPE_STRING "reason for inhibit"
     *                      A human-readable and possibly translated string
     *                      explaining the reason why idleness is inhibited
     *                      (such as 'Playing a movie').
     *  Returns:        DBUS_TYPE_UINT32 cookie
     *                  An opaque value identifying the inhibition request.
     *                  To be passed to UnInhibit when done.
     *  Description:    Request that saving the screen due to system idleness
     *                  be blocked until UnInhibit is called or the
     *                  calling process exits.
     *
     * https://specifications.freedesktop.org/idle-inhibit-spec/latest/re01.html
     * https://lists.freedesktop.org/archives/xdg/2007-March/009187.html
     */

    virtual bool Inhibit(const TQString& application_name, const TQString& reason_for_inhibit, TQ_UINT32& cookie, TQT_DBusError& error);

    /**
     *
     * Name:           UnInhibit
     * Args:           DBUS_TYPE_UINT32 cookie
     *                      A cookie representing the inhibition request,
     *                      as returned by the 'Inhibit' function.
     * Returns:        (nothing)
     * Description:    Cancel a previous call to Inhibit() identified by the cookie.
     */
    virtual bool UnInhibit(TQ_UINT32 cookie, TQT_DBusError& error);

    virtual void handleMethodReply(const TQT_DBusMessage& reply);
    virtual bool handleSignalSend(const TQT_DBusMessage& reply);
    virtual TQString objectPath() const;
    virtual bool handleMethodCall(const TQT_DBusMessage& message);

private:
    friend class ScreenSaverDBusWatcher;

    void handleDBusSignal(const TQT_DBusMessage& message);
    void notifyActiveChanged(bool active);
    void removeInhibitorsForSender(const TQString& sender);

    struct Inhibitor {
        TQString name;
        TQString value;
        TQString sender;
    };

    TQT_DBusConnection *m_connection;
    SaverEngine *m_saverEngine;
    TQMap<TQ_UINT32, Inhibitor> m_cookies;
    TQ_UINT32 m_cookieCount;

    DCOPRef m_kdesktopdcoprefobj;

    TQString m_currentSender;
    ScreenSaverDBusWatcher *m_dbusWatcher;

    /*
     * Compatibility-path instances delegate all D-Bus method calls to
     * the primary interface.  This keeps one inhibition/cookie state
     * while allowing each generated ScreenSaverNode to own a distinct
     * interface object.
     */
    ScreenSaverInterfaceImpl *m_delegate;
};

#endif /* KDESKTOP_SCREENSAVERINTERFACEIMPL_H_ */
