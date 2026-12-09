/*
 *
 * This file is part of the KDE project, module kdesktop.
 * Copyright (C) 1999 Geert Jansen <g.t.jansen@stud.tue.nl>
 * 
 * You can Freely distribute this program under the GNU General Public
 * License. See the file "COPYING" for the exact licensing terms.
 *
 *
 * Shared pixmap server for KDE.
 *
 * 5 Dec 99: Geert Jansen:
 *
 *	Initial implementation using the X11 selection mechanism.
 */

#include <assert.h>


#include <tdeapplication.h>
#include <kdebug.h>

#include <tqtimer.h>
#include <tqvaluelist.h>

#include <kxerrorhandler.h>

#include <X11/X.h>
#include <X11/Xlib.h>

#include "pixmapserver.h"

#ifndef None
#define None 0L
#endif

#ifdef __GNUC__
#define ID __PRETTY_FUNCTION__ << ": "
#else
#define ID "KPixmapServer: "
#endif

static const int CleanupIntervalMs = 5000;
static const int MaxTransferAgeTicks = 7;

KPixmapServer::KPixmapServer()
    : TQWidget(nullptr, "shpixmap comm window")
{
    tdeApp->installX11EventFilter(this);
    pixmap = XInternAtom(tqt_xdisplay(), "PIXMAP", false);
    m_CleanupTimer = new TQTimer(this);
    connect(m_CleanupTimer, TQ_SIGNAL(timeout()),
            this, TQ_SLOT(slotCleanupStaleTransfers()));
}


KPixmapServer::~KPixmapServer()
{
    if (tqt_xdisplay() && !m_Windows.isEmpty())
    {
        KXErrorHandler handler;
        for (WindowIterator it = m_Windows.begin(); it != m_Windows.end(); ++it)
        {
            XSelectInput(tqt_xdisplay(), it.key(), it.data().origEventMask);
        }
        handler.error(true);
        m_Windows.clear();
    }

    SelectionIterator it;
    for (it=m_Selections.begin(); it!=m_Selections.end(); it++)
	XSetSelectionOwner(tqt_xdisplay(), it.key(), None, CurrentTime);

    DataIterator it2;
    for (it2=m_Data.begin(); it2!=m_Data.end(); it2++)
	delete it2.data().pixmap;
}


void KPixmapServer::add(TQString name, TQPixmap *pm, bool overwrite)
{
    if (m_Names.contains(name)) 
    {
	if (overwrite)
	    remove(name);
	else return;
    }
	
    TQString str = TQString("KDESHPIXMAP:%1").arg(name);
    Atom sel = XInternAtom(tqt_xdisplay(), str.latin1(), false);
    KPixmapInode pi;
    pi.handle = pm->handle();
    pi.selection = sel;
    m_Names[name] = pi;

    TDESelectionInode si;
    si.name = name;
    si.handle = pm->handle();
    m_Selections[sel] = si;

    DataIterator it = m_Data.find(pm->handle());
    if (it == m_Data.end()) 
    {
	KPixmapData data;
	data.pixmap = pm;
	data.usecount = 0;
	data.refcount = 1;
	m_Data[pm->handle()] = data;
    } else
	it.data().refcount++;

    XSetSelectionOwner(tqt_xdisplay(), sel, winId(), CurrentTime);
}


void KPixmapServer::remove(TQString name)
{
    // Remove the name
    NameIterator it = m_Names.find(name);
    if (it == m_Names.end())
	return;
    KPixmapInode pi = it.data();
    m_Names.remove(it);

    // Remove and disown the selection
    SelectionIterator it2 = m_Selections.find(pi.selection);
    assert(it2 != m_Selections.end());
    m_Selections.remove(it2);
    XSetSelectionOwner(tqt_xdisplay(), pi.selection, None, CurrentTime);

    // Decrease refcount on data
    DataIterator it3 = m_Data.find(pi.handle);
    assert(it3 != m_Data.end());
    it3.data().refcount--;
    if (!it3.data().refcount && !it3.data().usecount) 
    {
	delete it3.data().pixmap;
	m_Data.remove(it3);
    }
}


TQStringList KPixmapServer::list()
{
    TQStringList lst;
    NameIterator it;
    for (it=m_Names.begin(); it!=m_Names.end(); it++)
	lst += it.key();
    return lst;
}


void KPixmapServer::setOwner(TQString name)
{
    NameIterator it = m_Names.find(name);
    if (it == m_Names.end())
	return;

    XSetSelectionOwner(tqt_xdisplay(), it.data().selection, winId(), CurrentTime);
}


bool KPixmapServer::x11Event(XEvent *event)
{
    // Handle SelectionRequest events by which a X client can request a
    // shared pixmap.

    if (event->type == SelectionRequest) 
    {
	XSelectionRequestEvent *ev = &event->xselectionrequest;

	// Build negative reply
	XEvent reply;
	reply.type = SelectionNotify;
	reply.xselection.display = tqt_xdisplay();
	reply.xselection.requestor = ev->requestor;
	reply.xselection.selection = ev->selection;
	reply.xselection.target = ev->target;
	reply.xselection.property = None;
	reply.xselection.time = ev->time;

	// Check if we know about this selection
	Atom sel = ev->selection;
	SelectionIterator it = m_Selections.find(sel);
	if (it == m_Selections.end())
	    return false;
	TDESelectionInode si = it.data();

        if (ev->requestor == None)
            return true;

	// Only convert to PIXMAP into a valid requestor property
        const bool invalidTarget = (ev->target != pixmap);
        const bool missingProperty = (ev->property == None);
        if (invalidTarget || missingProperty)
	{
	    kdDebug(1204) << ID << "illegal target or missing property\n";
            KXErrorHandler handler;
	    XSendEvent(tqt_xdisplay(), ev->requestor, false, 0, &reply);
            handler.error(true);
	    return true;
	}

	// Check if there is no transaction in progress to the same (window, property)
        WindowIterator winIt = m_Windows.find(ev->requestor);
        const bool alreadyTracked = (winIt != m_Windows.end());
        const bool transferBusy = (alreadyTracked && winIt.data().transfers.contains(ev->property));
        if (transferBusy)
	{
	    kdDebug(1204) << ID << "selection is busy.\n";
            KXErrorHandler handler;
	    XSendEvent(tqt_xdisplay(), ev->requestor, false, 0, &reply);
            handler.error(true);
	    return true;
	}

	// Check if the selection was not deleted
	DataIterator it2 = m_Data.find(si.handle);
	if (it2 == m_Data.end()) 
	{
	    kdDebug(1204) << ID << "selection has been deleted.\n";
            KXErrorHandler handler;
	    XSendEvent(tqt_xdisplay(), ev->requestor, false, 0, &reply);
            handler.error(true);
	    return true;
	}

	kdDebug(1204) << ID << "request for " << si.name << "\n";

        // Watch PropertyChangeMask (for PropertyDelete) and StructureNotifyMask
        // (for DestroyNotify) before passing the pixmap handle, guarding against
        // requestors that vanish mid-flight.
        long origEventMask = 0;
        KXErrorHandler handler;
        if (!alreadyTracked)
        {
            XWindowAttributes attr;
            const bool gotAttrs = (XGetWindowAttributes(tqt_xdisplay(), ev->requestor, &attr) != 0);
            if (!gotAttrs || handler.error(false))
            {
                kdDebug(1204) << ID << "requestor window vanished before property transfer\n";
                return true;
            }
            origEventMask = attr.your_event_mask;
            XSelectInput(tqt_xdisplay(), ev->requestor, origEventMask | PropertyChangeMask | StructureNotifyMask);
        }

	// All OK: pass the pixmap handle.
	XChangeProperty(tqt_xdisplay(), ev->requestor, ev->property, pixmap,
		32, PropModeReplace, (unsigned char *) &si.handle, 1);

	// Acknowledge to the client and return
	reply.xselection.property = ev->property;
	XSendEvent(tqt_xdisplay(), ev->requestor, false, 0, &reply);

        if (handler.error(true))
        {
            kdDebug(1204) << ID << "X error transferring pixmap to requestor " << ev->requestor << "\n";
            if (!alreadyTracked)
            {
                KXErrorHandler restoreHandler;
                XSelectInput(tqt_xdisplay(), ev->requestor, origEventMask);
                restoreHandler.error(true);
            }
            return true;
        }

        if (!alreadyTracked)
        {
            KPixmapWindowTransfers wt;
            wt.origEventMask = origEventMask;
            winIt = m_Windows.insert(ev->requestor, wt);
        }

        KPixmapTransfer transfer;
        transfer.handle = si.handle;
        transfer.ageTicks = 0;
        winIt.data().transfers.insert(ev->property, transfer);
        it2.data().usecount++;
        updateCleanupTimer();
	return true;
    }

    // ICCCM says that the target property is to be deleted by the
    // requestor. We are notified of this by a PropertyDelete PropertyNotify.
    // Only then, or if the requestor window is destroyed or times out, can we
    // release our usecount on the pixmap.

    if (event->type == PropertyNotify) 
    {
	XPropertyEvent *ev = &event->xproperty;
        const bool isRealDelete = (!ev->send_event && (ev->state == PropertyDelete));
        if (isRealDelete)
        {
            releaseTransfer(ev->window, ev->atom);
        }
        return false;
    }

    if (event->type == DestroyNotify)
    {
        XDestroyWindowEvent *ev = &event->xdestroywindow;
        if (!ev->send_event)
        {
            releaseWindowTransfers(ev->window, false);
        }
        return false;
    }
        
    // Handle SelectionClear events.

    if (event->type == SelectionClear) 
    {
	XSelectionClearEvent *ev = &event->xselectionclear;

	SelectionIterator it = m_Selections.find(ev->selection);
	if (it == m_Selections.end())
	    return false;

	emit selectionCleared(it.data().name);
	return  true;
    }

    // Process further
    return false;
}


void KPixmapServer::updateCleanupTimer()
{
    if (m_Windows.isEmpty())
    {
        if (m_CleanupTimer->isActive())
        {
            m_CleanupTimer->stop();
        }
    }
    else if (!m_CleanupTimer->isActive())
    {
        m_CleanupTimer->start(CleanupIntervalMs);
    }
}


void KPixmapServer::releasePixmapUse(HANDLE handle)
{
    DataIterator it = m_Data.find(handle);
    if (it == m_Data.end())
        return;

    if (it.data().usecount > 0)
    {
        it.data().usecount--;
    }

    const bool noLongerReferenced = (!it.data().usecount && !it.data().refcount);
    if (noLongerReferenced)
    {
        delete it.data().pixmap;
        m_Data.remove(it);
    }
}


void KPixmapServer::releaseTransfer(Window win, Atom prop)
{
    WindowIterator winIt = m_Windows.find(win);
    if (winIt == m_Windows.end())
        return;

    TransferIterator trIt = winIt.data().transfers.find(prop);
    if (trIt == winIt.data().transfers.end())
        return;

    HANDLE handle = trIt.data().handle;
    winIt.data().transfers.remove(trIt);

    if (winIt.data().transfers.isEmpty())
    {
        long origEventMask = winIt.data().origEventMask;
        m_Windows.remove(winIt);

        KXErrorHandler handler;
        XSelectInput(tqt_xdisplay(), win, origEventMask);
        handler.error(true);
    }

    releasePixmapUse(handle);
    updateCleanupTimer();
}


void KPixmapServer::releaseWindowTransfers(Window win, bool windowAlive)
{
    WindowIterator winIt = m_Windows.find(win);
    if (winIt == m_Windows.end())
        return;

    TQValueList<HANDLE> handles;
    for (TransferIterator trIt = winIt.data().transfers.begin(); trIt != winIt.data().transfers.end(); ++trIt)
    {
        handles.append(trIt.data().handle);
    }

    long origEventMask = winIt.data().origEventMask;
    m_Windows.remove(winIt);

    if (windowAlive)
    {
        KXErrorHandler handler;
        XSelectInput(tqt_xdisplay(), win, origEventMask);
        handler.error(true);
    }

    for (TQValueList<HANDLE>::ConstIterator it = handles.begin(); it != handles.end(); ++it)
    {
        releasePixmapUse(*it);
    }

    updateCleanupTimer();
}


void KPixmapServer::slotCleanupStaleTransfers()
{
    if (m_Windows.isEmpty())
    {
        updateCleanupTimer();
        return;
    }

    TQValueList<HANDLE> expiredHandles;
    bool needSync = false;
    KXErrorHandler handler;

    for (WindowIterator winIt = m_Windows.begin(); winIt != m_Windows.end(); )
    {
        WindowIterator curWin = winIt++;
        TQMap<Atom, KPixmapTransfer> &transfers = curWin.data().transfers;

        for (TransferIterator trIt = transfers.begin(); trIt != transfers.end(); )
        {
            TransferIterator curTr = trIt++;
            curTr.data().ageTicks++;
            if (curTr.data().ageTicks >= MaxTransferAgeTicks)
            {
                kdDebug(1204) << ID << "expiring abandoned pixmap transfer on window " << curWin.key() << "\n";
                expiredHandles.append(curTr.data().handle);
                transfers.remove(curTr);
            }
        }

        if (transfers.isEmpty())
        {
            XSelectInput(tqt_xdisplay(), curWin.key(), curWin.data().origEventMask);
            m_Windows.remove(curWin);
            needSync = true;
        }
    }

    if (needSync)
    {
        handler.error(true);
    }

    for (TQValueList<HANDLE>::ConstIterator it = expiredHandles.begin(); it != expiredHandles.end(); ++it)
    {
        releasePixmapUse(*it);
    }

    updateCleanupTimer();
}

#include "pixmapserver.moc"
