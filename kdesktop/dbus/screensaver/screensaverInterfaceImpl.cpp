/*
 * screensaverInterfaceImpl.cpp
 *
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

#include "screensaverInterfaceImpl.h"
#include "screensaverdbuswatcher.h"

#include <tqvaluelist.h>
#include <tqdbusmessage.h>
#include <tqdbusdata.h>


static const char *const DBUS_DAEMON_PATH =
        "/org/freedesktop/DBus";

static const char *const DBUS_DAEMON_INTERFACE =
        "org.freedesktop.DBus";


ScreenSaverInterfaceImpl::ScreenSaverInterfaceImpl(
        TQT_DBusConnection &conn,
        SaverEngine &saverEngine) :
        m_connection(&conn),
        m_cookieCount(1),
        m_kdesktopdcoprefobj("kdesktop", "KScreensaverIface"),
        m_currentSender(TQString::null),
        m_dbusWatcher(nullptr),
        m_delegate(nullptr)
{
    m_dbusWatcher =
            new ScreenSaverDBusWatcher(this, conn, saverEngine);
}

ScreenSaverInterfaceImpl::ScreenSaverInterfaceImpl(
        TQT_DBusConnection &conn,
        ScreenSaverInterfaceImpl &delegate) :
        m_connection(&conn),
        m_cookieCount(1),
        m_kdesktopdcoprefobj("kdesktop", "KScreensaverIface"),
        m_currentSender(TQString::null),
        m_dbusWatcher(nullptr),
        m_delegate(&delegate)
{
}

ScreenSaverInterfaceImpl::~ScreenSaverInterfaceImpl()
{
    delete m_dbusWatcher;
    m_dbusWatcher = nullptr;
}

void ScreenSaverInterfaceImpl::restoreState()
{
    if (m_cookies.isEmpty())
        return;

    DCOPReply reply =
            m_kdesktopdcoprefobj.call(
                    "setIdleInhibited", false);

    bool result = false;

    if (!reply.isValid() ||
        !reply.get(result) ||
        !result)
    {
        tqWarning(
                "Failed to clear screen saver idle inhibition");
    }

    m_cookies.clear();
}

/*!
 * Implement virtual methods
 *
 */
void ScreenSaverInterfaceImpl::handleMethodReply(const TQT_DBusMessage &reply)
{
    m_connection->send(reply);
}

bool ScreenSaverInterfaceImpl::handleSignalSend(const TQT_DBusMessage &reply)
{
    handleMethodReply(reply);
    return true;
}

bool ScreenSaverInterfaceImpl::handleMethodCall(
        const TQT_DBusMessage &message)
{
    /*
     * The legacy /ScreenSaver object owns a lightweight interface
     * instance which forwards the complete method call to the primary
     * implementation.  In particular, Inhibit reaches the primary
     * handleMethodCall(), so the caller's unique D-Bus sender and the
     * shared cookie space are preserved.
     */
    if (m_delegate)
        return m_delegate->handleMethodCall(message);

    const bool inhibitCall =
            message.interface() == "org.freedesktop.ScreenSaver" &&
            message.member() == "Inhibit";

    if (inhibitCall)
        m_currentSender = message.sender();

    const bool handled =
            org::freedesktop::ScreenSaverInterface::
                    handleMethodCall(message);

    if (inhibitCall)
        m_currentSender = TQString::null;

    return handled;
}

TQString ScreenSaverInterfaceImpl::objectPath() const
{
    return TQString(DBUS_SCREENSAVER_SERVICE_PATH);
}

bool ScreenSaverInterfaceImpl::GetActive(bool &retval, TQT_DBusError &dbuserror)
{

    DCOPReply reply = m_kdesktopdcoprefobj.call("isBlanked");
    retval = false;
    if (!reply.isValid())
    {
        TQString e("ScreenSaverInterfaceImpl::GetActive(): there was some error using DCOP.");
        tqDebug(e);
        dbuserror = TQT_DBusError::stdFailed(e);
        return false;
    }
    else
    {
        if (!reply.get(retval))
        {
            TQString e("ScreenSaverInterfaceImpl::GetActive(): there was some error getting the value from DCOPReply");
            tqDebug(e);
            dbuserror = TQT_DBusError::stdFailed(e);
            return false;
        }
    }
    return true;
}

bool ScreenSaverInterfaceImpl::Lock(TQT_DBusError &dbuserror)
{

    DCOPReply reply = m_kdesktopdcoprefobj.call("lock");
    if (!reply.isValid())
    {
        TQString e("ScreenSaverInterfaceImpl::Lock: there was some error using DCOP.");
        tqDebug(e);
        dbuserror = TQT_DBusError::stdFailed(e);
        return false;
    }
    return true;
}

bool ScreenSaverInterfaceImpl::SetActive(bool &retval, bool b, TQT_DBusError &dbuserror)
{

    DCOPReply reply = (b == true) ? m_kdesktopdcoprefobj.call("save") : m_kdesktopdcoprefobj.call("quit") ;
    if (!reply.isValid())
    {
        TQString e("ScreenSaverInterfaceImpl::SetActive: there was some error using DCOP.");
        tqDebug(e);
        dbuserror = TQT_DBusError::stdFailed(e);
        retval = false;
    }
    else
    {
        retval = true;
    }
    return retval;
}

bool ScreenSaverInterfaceImpl::Inhibit(
        const TQString &application_name,
        const TQString &reason_for_inhibit,
        TQ_UINT32 &cookie,
        TQT_DBusError &dbuserror)
{
    if (m_currentSender.isEmpty())
    {
        dbuserror = TQT_DBusError::stdFailed(
                TQString("Unable to determine D-Bus caller"));
        return false;
    }

    /*
     * Only the transition from zero to one inhibitors changes
     * the SaverEngine state.
     */
    if (m_cookies.isEmpty())
    {
        DCOPReply reply =
                m_kdesktopdcoprefobj.call(
                        "setIdleInhibited", true);

        bool result = false;

        if (!reply.isValid() ||
            !reply.get(result) ||
            !result)
        {
            dbuserror = TQT_DBusError::stdFailed(
                    TQString(
                        "Failed to inhibit idle screen saving"));
            return false;
        }
    }

    /*
     * Never use cookie zero and don't collide with an active
     * cookie if the counter wraps.
     */
    do
    {
        cookie = m_cookieCount++;

        if (m_cookieCount == 0)
            m_cookieCount = 1;
    }
    while (cookie == 0 ||
           m_cookies.find(cookie) != m_cookies.end());

    Inhibitor value;
    value.name = application_name;
    value.value = reason_for_inhibit;
    value.sender = m_currentSender;

    m_cookies.insert(cookie, value);

    tqDebug(TQString(
            "Inhibit: cookie(%1), application(%2), reason(%3)")
            .arg(cookie)
            .arg(application_name)
            .arg(reason_for_inhibit)
            .local8Bit());

    return true;
}

bool ScreenSaverInterfaceImpl::UnInhibit(
        TQ_UINT32 cookie,
        TQT_DBusError &dbuserror)
{
    TQMap<TQ_UINT32, Inhibitor>::Iterator it =
            m_cookies.find(cookie);

    if (it == m_cookies.end())
    {
        dbuserror = TQT_DBusError::stdFailed(
                TQString(
                    "Invalid inhibition cookie %1").arg(cookie));
        return false;
    }

    tqDebug(TQString(
            "UnInhibit: cookie(%1), application(%2), reason(%3)")
            .arg(cookie)
            .arg(it.data().name)
            .arg(it.data().value)
            .local8Bit());

    /*
     * Clear SaverEngine inhibition before removing the last cookie.
     * If DCOP fails, retain the cookie so internal state remains
     * consistent.
     */
    if (m_cookies.count() == 1)
    {
        DCOPReply reply =
                m_kdesktopdcoprefobj.call(
                        "setIdleInhibited", false);

        bool result = false;

        if (!reply.isValid() ||
            !reply.get(result) ||
            !result)
        {
            dbuserror = TQT_DBusError::stdFailed(
                    TQString(
                        "Failed to clear idle screen saving inhibition"));
            return false;
        }
    }

    m_cookies.remove(cookie);

    return true;
}


void ScreenSaverInterfaceImpl::notifyActiveChanged(
        bool active)
{
    /*
     * The generated interface emits on the standard modern path.
     */
    emitActiveChanged(active);

    /*
     * Older KDE-era clients listen on /ScreenSaver.  Both object
     * paths expose the same backend, so mirror the state signal on
     * the compatibility path as well.
     */
    TQT_DBusMessage legacySignal =
            TQT_DBusMessage::signal(
                    TQString(DBUS_SCREENSAVER_LEGACY_PATH),
                    "org.freedesktop.ScreenSaver",
                    "ActiveChanged");

    legacySignal << TQT_DBusData::fromBool(active);

    handleSignalSend(legacySignal);
}


void ScreenSaverInterfaceImpl::handleDBusSignal(
        const TQT_DBusMessage &message)
{
    if (message.path() != DBUS_DAEMON_PATH ||
        message.interface() != DBUS_DAEMON_INTERFACE ||
        message.member() != "NameOwnerChanged" ||
        message.count() < 3)
    {
        return;
    }

    const TQString name = message[0].toString();
    const TQString oldOwner = message[1].toString();
    const TQString newOwner = message[2].toString();

    /*
     * Method-call senders on a bus are unique names (:1.x).
     * When that connection disappears, its unique name loses
     * its owner.
     */
    if (!name.startsWith(":") ||
        oldOwner.isEmpty() ||
        !newOwner.isEmpty())
    {
        return;
    }

    removeInhibitorsForSender(name);
}


void ScreenSaverInterfaceImpl::removeInhibitorsForSender(
        const TQString &sender)
{
    TQValueList<TQ_UINT32> cookies;

    TQMap<TQ_UINT32, Inhibitor>::ConstIterator it;

    for (it = m_cookies.begin();
         it != m_cookies.end();
         ++it)
    {
        if (it.data().sender == sender)
            cookies.append(it.key());
    }

    if (cookies.isEmpty())
        return;

    /*
     * If this client owns every remaining inhibitor, restore idle
     * handling before dropping the cookies. This keeps the internal
     * cookie state consistent if the DCOP operation fails.
     */
    if (cookies.count() == m_cookies.count())
    {
        DCOPReply reply =
                m_kdesktopdcoprefobj.call(
                        "setIdleInhibited", false);

        bool result = false;

        if (!reply.isValid() ||
            !reply.get(result) ||
            !result)
        {
            tqWarning(
                    "Failed to clear idle inhibition after "
                    "D-Bus client disconnect");
            return;
        }
    }

    TQValueList<TQ_UINT32>::ConstIterator cookieIt;

    for (cookieIt = cookies.begin();
         cookieIt != cookies.end();
         ++cookieIt)
    {
        tqDebug(TQString(
                "Removing inhibitor cookie(%1) for disconnected "
                "D-Bus client(%2)")
                .arg(*cookieIt)
                .arg(sender)
                .local8Bit());

        m_cookies.remove(*cookieIt);
    }
}
