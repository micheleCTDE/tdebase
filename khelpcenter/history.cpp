/*
 *  This file is part of the TDE Help Center
 *
 *  Copyright (C) 2002 Frerich Raabe <raabe@kde.org>
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */
#include "history.h"
#include "view.h"

#include <tdeaction.h>
#include <tdeapplication.h>
#include <kdebug.h>
#include <tdemainwindow.h>
#include <tdepopupmenu.h>
#include <kstdguiitem.h>
#include <kstringhandler.h>



using namespace KHC;

History *History::m_instance = 0;

History &History::self()
{
  if  ( !m_instance )
    m_instance = new History;
  return *m_instance;
}

History::History() : TQObject(),
  m_goBuffer( 0 ), m_backAction( 0 ), m_forwardAction( 0 )
{
  m_entries.setAutoDelete( true );
}

History::~History()
{
}

void History::setupActions( TDEActionCollection *coll )
{
  TQPair<KGuiItem, KGuiItem> backForward = KStdGuiItem::backAndForward();

  TDEToolBarPopupAction *backAction = new TDEToolBarPopupAction( backForward.first, ALT+Key_Left,
      this, TQ_SLOT( back() ), coll, "back" );
  m_backAction = backAction;
  m_backActions.append( backAction );
  connect( backAction, TQ_SIGNAL( destroyed( TQObject* ) ),
           TQ_SLOT( actionDestroyed( TQObject* ) ) );
  connect( backAction->popupMenu(), TQ_SIGNAL( activated( int ) ),
           TQ_SLOT( backActivated( int ) ) );
  connect( backAction->popupMenu(), TQ_SIGNAL( aboutToShow() ),
           TQ_SLOT( fillBackMenu() ) );
  backAction->setEnabled( false );

  TDEToolBarPopupAction *forwardAction = new TDEToolBarPopupAction( backForward.second, ALT+Key_Right,
      this, TQ_SLOT( forward() ), coll,
      "forward" );
  m_forwardAction = forwardAction;
  m_forwardActions.append( forwardAction );
  connect( forwardAction, TQ_SIGNAL( destroyed( TQObject* ) ),
           TQ_SLOT( actionDestroyed( TQObject* ) ) );
  connect( forwardAction->popupMenu(), TQ_SIGNAL( activated( int ) ),
           TQ_SLOT( forwardActivated( int ) ) );
  connect( forwardAction->popupMenu(), TQ_SIGNAL( aboutToShow() ),
           TQ_SLOT( fillForwardMenu() ) );
  forwardAction->setEnabled( false );
}

void History::installMenuBarHook( TDEMainWindow *mainWindow )
{
  TQPopupMenu *goMenu = dynamic_cast<TQPopupMenu *>(
      mainWindow->guiFactory()->container( "go_web", mainWindow ) );
  if ( goMenu ) {
    connect( goMenu, TQ_SIGNAL( aboutToShow() ), TQ_SLOT( fillGoMenu() ) );
    connect( goMenu, TQ_SIGNAL( activated( int ) ),
             TQ_SLOT( goMenuActivated( int ) ) );
    m_goMenuIndex = goMenu->count();
  }
}

void History::createEntry()
{
  kdDebug() << "History::createEntry()" << endl;

  // First, remove any forward history
  Entry * current = m_entries.current();
  if (current)
  {
    m_entries.at( m_entries.count() - 1 ); // go to last one
    for ( ; m_entries.current() != current ; )
    {
      if ( !m_entries.removeLast() ) { // and remove from the end (faster and easier)
        Q_ASSERT(0);
        return;
      }
      else
        m_entries.at( m_entries.count() - 1 );
    }
    // Now current is the current again.

    // If current entry is empty reuse it.
    if ( !current->view ) return;
  }

  // Append a new entry
  m_entries.append( new Entry ); // made current
  Q_ASSERT( m_entries.at() == (int) m_entries.count() - 1 );
}

void History::updateCurrentEntry( View *view )
{
  if ( m_entries.isEmpty() )
    return;

  KURL url = view->url();
  
  Entry *current = m_entries.current();

  TQDataStream stream( current->buffer, IO_WriteOnly );
  view->browserExtension()->saveState( stream );

  current->view = view;

  if ( url.isEmpty() ) {
    kdDebug() << "History::updateCurrentEntry(): internal url" << endl;
    url = view->internalUrl();
  }

  kdDebug() << "History::updateCurrentEntry(): " << view->title()
            << " (URL: " << url.url() << ")" << endl;

  current->url = url;
  current->title = view->title();

  current->search = view->state() == View::Search;
}

void History::removeView( View *view )
{
  if ( !view || m_entries.isEmpty() )
    return;

  Entry *oldCurrent = m_entries.current();
  const int oldPosition = m_entries.at();
  int removedBeforeCurrent = 0;
  bool currentRemoved = false;
  bool removedAny = false;

  for ( int i = static_cast<int>( m_entries.count() ) - 1; i >= 0; --i ) {
    Entry *entry = m_entries.at( i );
    if ( static_cast<View *>( entry->view ) == view ) {
      removedAny = true;
      if ( i < oldPosition )
        ++removedBeforeCurrent;
      if ( entry == oldCurrent ) {
        currentRemoved = true;
        oldCurrent = 0;
      }
      delete m_entries.take( i );
    }
  }

  if ( !m_entries.isEmpty() ) {
    if ( !removedAny && oldCurrent ) {
      m_entries.findRef( oldCurrent );
    } else {
      int newPosition = oldPosition - removedBeforeCurrent;
      if ( currentRemoved )
        --newPosition;
      if ( newPosition < 0 )
        newPosition = 0;
      if ( newPosition >= static_cast<int>( m_entries.count() ) )
        newPosition = static_cast<int>( m_entries.count() ) - 1;
      m_entries.at( newPosition );
    }
  }

  updateActions();
}

void History::updateActions()
{
  TQPtrListIterator<TDEToolBarPopupAction> backIt( m_backActions );
  for ( ; backIt.current(); ++backIt )
    backIt.current()->setEnabled( canGoBack() );

  TQPtrListIterator<TDEToolBarPopupAction> forwardIt( m_forwardActions );
  for ( ; forwardIt.current(); ++forwardIt )
    forwardIt.current()->setEnabled( canGoForward() );
}

void History::back()
{
  kdDebug( 1400 ) << "History::back()" << endl;
  goHistoryActivated( -1 );
}

void History::backActivated( int id )
{
  kdDebug( 1400 ) << "History::backActivated(): id = " << id << endl;
  TQPopupMenu *menu = popupMenuForSender( m_backActions );
  if ( !menu ) return;
  const int index = menu->indexOf( id );
  if ( index >= 0 ) goHistoryActivated( -( index + 1 ) );
}

void History::forward()
{
  kdDebug( 1400 ) << "History::forward()" << endl;
  goHistoryActivated( 1 );
}

void History::forwardActivated( int id )
{
  kdDebug( 1400 ) << "History::forwardActivated(): id = " << id << endl;
  TQPopupMenu *menu = popupMenuForSender( m_forwardActions );
  if ( !menu ) return;
  const int index = menu->indexOf( id );
  if ( index >= 0 ) goHistoryActivated( index + 1 );
}

void History::goHistoryActivated( int steps )
{
  kdDebug( 1400 ) << "History::goHistoryActivated(): m_goBuffer = " << m_goBuffer << endl;
  if ( m_goBuffer )
    return;
  m_goBuffer = steps;
  TQTimer::singleShot( 0, this, TQ_SLOT( goHistoryDelayed() ) );
}

void History::goHistoryDelayed()
{
  kdDebug( 1400 ) << "History::goHistoryDelayed(): m_goBuffer = " << m_goBuffer << endl;
  if ( !m_goBuffer )
    return;
  int steps = m_goBuffer;
  m_goBuffer = 0;
  goHistory( steps );
}

void History::goHistory( int steps )
{
  kdDebug() << "History::goHistory(): " << steps << endl;

  // If current entry is empty remove it.
  Entry *current = m_entries.current();
  if ( current && !current->view ) m_entries.remove();

  int newPos = m_entries.at() + steps;

  current = m_entries.at( newPos );
  if ( !current ) {
    kdError() << "No History entry at position " << newPos << endl;
    return;
  }

  if ( !current->view ) {
    kdWarning() << "Empty history entry." << endl;
    return;
  }

  // Keep a guarded snapshot: synchronous navigation signals can mutate the
  // history or destroy the window that owns the selected view.
  Entry historyEntry( *current );
  TQGuardedPtr<View> targetView = historyEntry.view;

  if ( historyEntry.search ) {
    kdDebug() << "History::goHistory(): search" << endl;
    if ( targetView )
      targetView->lastSearch();
    return;
  }

  if ( historyEntry.url.protocol() == "khelpcenter" ) {
    kdDebug() << "History::goHistory(): internal" << endl;
    emit goInternalUrl( historyEntry.url );
    return;
  }

  kdDebug() << "History::goHistory(): restore state" << endl;

  emit goUrl( historyEntry.url );

  if ( !targetView ) {
    // The view owning this entry may have been closed. The URL can still be
    // opened by a surviving window, but its browser state cannot be restored.
    updateActions();
    return;
  }

  historyEntry.buffer.detach();
  TQDataStream stream( historyEntry.buffer, IO_ReadOnly );

  targetView->closeURL();
  if ( !targetView ) {
    updateActions();
    return;
  }
  updateCurrentEntry( targetView );
  targetView->browserExtension()->restoreState( stream );

  updateActions();
}

void History::fillBackMenu()
{
  TQPopupMenu *menu = popupMenuForSender( m_backActions );
  if ( !menu ) return;
  menu->clear();
  fillHistoryPopup( menu, true, false, false );
}

void History::fillForwardMenu()
{
  TQPopupMenu *menu = popupMenuForSender( m_forwardActions );
  if ( !menu ) return;
  menu->clear();
  fillHistoryPopup( menu, false, true, false );
}

TQPopupMenu *History::popupMenuForSender( const TQPtrList<TDEToolBarPopupAction> &actions )
{
  const TQObject *source = sender();
  TQPtrListIterator<TDEToolBarPopupAction> it( actions );
  for ( ; it.current(); ++it ) {
    if ( it.current()->popupMenu() == source )
      return it.current()->popupMenu();
  }
  return 0;
}

void History::actionDestroyed( TQObject *object )
{
  TDEToolBarPopupAction *action = static_cast<TDEToolBarPopupAction *>( object );
  if ( action == m_backAction ) {
    m_backAction = 0;
  }
  if ( action == m_forwardAction ) {
    m_forwardAction = 0;
  }
  m_backActions.remove( action );
  m_forwardActions.remove( action );
  if ( !m_backAction ) m_backAction = m_backActions.last();
  if ( !m_forwardAction ) m_forwardAction = m_forwardActions.last();
}

void History::fillGoMenu()
{
  TQPopupMenu *goMenu = dynamic_cast<TQPopupMenu *>( const_cast<TQObject *>( sender() ) );
  if ( !goMenu || m_goMenuIndex == -1 )
    return;

  for ( int i = goMenu->count() - 1 ; i >= m_goMenuIndex; i-- )
    goMenu->removeItemAt( i );

  if ( m_entries.isEmpty() ) {
    m_goMenuHistoryStartPos = -1;
    m_goMenuHistoryCurrentPos = -1;
    return;
  }

  // TODO perhaps smarter algorithm (rename existing items, create new ones only if not enough) ?

  // Ok, we want to show 10 items in all, among which the current url...

  if ( m_entries.count() <= 9 )
  {
    // First case: limited history in both directions -> show it all
    m_goMenuHistoryStartPos = m_entries.count() - 1; // Start right from the end
  } else
    // Second case: big history, in one or both directions
  {
    // Assume both directions first (in this case we place the current URL in the middle)
    m_goMenuHistoryStartPos = m_entries.at() + 4;

    // Forward not big enough ?
    if ( m_entries.at() > (int)m_entries.count() - 4 )
      m_goMenuHistoryStartPos = m_entries.count() - 1;
  }
  Q_ASSERT( m_goMenuHistoryStartPos >= 0 && (uint)m_goMenuHistoryStartPos < m_entries.count() );
  m_goMenuHistoryCurrentPos = m_entries.at(); // for slotActivated
  fillHistoryPopup( goMenu, false, false, true, m_goMenuHistoryStartPos );
}

void History::goMenuActivated( int id )
{
  TQPopupMenu *goMenu = dynamic_cast<TQPopupMenu *>( const_cast<TQObject *>( sender() ) );
  if ( !goMenu )
    return;
  if ( m_goMenuHistoryStartPos < 0 || m_entries.isEmpty() )
    return;

  // 1 for first item in the list, etc.
  int index = goMenu->indexOf(id) - m_goMenuIndex + 1;
  if ( index > 0 )
  {
    kdDebug(1400) << "Item clicked has index " << index << endl;
    // -1 for one step back, 0 for don't move, +1 for one step forward, etc.
    int steps = ( m_goMenuHistoryStartPos+1 ) - index - m_goMenuHistoryCurrentPos; // make a drawing to understand this :-)
    kdDebug(1400) << "Emit activated with steps = " << steps << endl;
    goHistory( steps );
  }
}

void History::fillHistoryPopup( TQPopupMenu *popup, bool onlyBack, bool onlyForward, bool checkCurrentItem, uint startPos )
{
  Q_ASSERT ( popup ); // kill me if this 0... :/

  Entry * current = m_entries.current();
  TQPtrListIterator<Entry> it( m_entries );
  if (onlyBack || onlyForward)
  {
    it += m_entries.at(); // Jump to current item
    if ( !onlyForward ) --it; else ++it; // And move off it
  } else if ( startPos )
    it += startPos; // Jump to specified start pos

  uint i = 0;
  while ( it.current() )
  {
    TQString text = it.current()->title;
    text = KStringHandler::csqueeze(text, 50); //CT: squeeze
    text.replace( "&", "&&" );
    if ( checkCurrentItem && it.current() == current )
    {
      int id = popup->insertItem( text ); // no pixmap if checked
      popup->setItemChecked( id, true );
    } else
      popup->insertItem( text );
    if ( ++i > 10 )
      break;
    if ( !onlyForward ) --it; else ++it;
  }
}

bool History::canGoBack() const
{
  return m_entries.at() > 0;
}

bool History::canGoForward() const
{
  return m_entries.at() != static_cast<int>( m_entries.count() ) - 1;
}

#include "history.moc"
