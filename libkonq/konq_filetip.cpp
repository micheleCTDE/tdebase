/* This file is part of the KDE projects
   Copyright (C) 1998, 1999 Torben Weis <weis@kde.org>
   Copyright (C) 2000, 2001, 2002 David Faure <david@mandrakesoft.com>
   Copyright (C) 2004 Martin Koller <m.koller@surfeu.at>

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public
   License as published by the Free Software Foundation; either
   version 2 of the License, or (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; see the file COPYING.  If not, write to
   the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
   Boston, MA 02110-1301, USA.
*/

#include <konq_filetip.h>

#include <tdefileitem.h>
#include <tdeglobalsettings.h>
#include <tdeapplication.h>

#include <tqlabel.h>
#include <tqtooltip.h>
#include <tqlayout.h>
#include <tqpainter.h>
#include <tqscrollview.h>
#include <tqtimer.h>
#include <tqpointarray.h>
#include <tqapplication.h>


//--------------------------------------------------------------------------------

// Tip colours from the current application/style window palette:
//   fill       → window background
//   text/arrow → window foreground
//   1px border → black (required for the X11 drop-shadow outline)
static TQPalette windowTipPalette()
{
    const TQColorGroup &ag = TQToolTip::palette().active();
    const TQColor bg = ag.background();
    const TQColor fg = ag.foreground();
    const TQColor border(TQt::black);

    // foreground, background, light, dark, mid, text, base
    // Put black into light/dark/mid so Plain|Box draws a black outline.
    TQColorGroup cg(border, bg,
                   border, border, border,
                   fg, bg);
    return TQPalette(cg, cg, cg);
}


// KFileItem::getToolTipText() embeds <font color="black"> so the tip stays
// readable on the classic yellow tooltip. On a dark window background that
// hard-coded black is wrong — rewrite it to the window foreground colour.
static TQString recolorTipHtml( const TQString &html, const TQColor &fg )
{
    TQString out = html;
    const TQString hex = fg.name(); // "#rrggbb"
    out.replace( TQString::fromLatin1( "color=\"black\"" ),
                 TQString::fromLatin1( "color=\"%1\"" ).arg( hex ) );
    out.replace( TQString::fromLatin1( "color='black'" ),
                 TQString::fromLatin1( "color='%1'" ).arg( hex ) );
    return out;
}

static void applyWindowTipPalette( TQWidget *frame, TQLabel *textLabel, TQLabel *iconLabel )
{
    const TQPalette tipPal = windowTipPalette();
    const TQColor bg = tipPal.active().background();
    const TQColor fg = tipPal.active().text();

    frame->setPalette( tipPal );
    frame->setPaletteBackgroundColor( bg );
    // Black outline for the 1px Plain|Box frame (drop-shadow).
    frame->setPaletteForegroundColor( TQt::black );

    if ( textLabel ) {
        textLabel->setPalette( tipPal );
        textLabel->setPaletteBackgroundColor( bg );
        textLabel->setPaletteForegroundColor( fg );
        // Rich text uses the Text colour role for default content colour.
        TQPalette lp = textLabel->palette();
        lp.setColor( TQColorGroup::Text, fg );
        lp.setColor( TQColorGroup::Foreground, fg );
        textLabel->setPalette( lp );
    }
    if ( iconLabel ) {
        iconLabel->setPalette( tipPal );
        iconLabel->setPaletteBackgroundColor( bg );
    }
}

// Small filled triangle in the window foreground colour (not a fixed black PNG).
static void drawCornerArrow( TQPainter *p, int corner, int w, int h, const TQColor &fg )
{
    const int s = 8;
    TQPointArray tri(3);

    switch ( corner ) {
        case 0: // upper left
            tri.setPoint( 0, 3, 3 + s );
            tri.setPoint( 1, 3, 3 );
            tri.setPoint( 2, 3 + s, 3 );
            break;
        case 1: // upper right
            tri.setPoint( 0, w - 3 - s, 3 );
            tri.setPoint( 1, w - 3, 3 );
            tri.setPoint( 2, w - 3, 3 + s );
            break;
        case 2: // lower left
            tri.setPoint( 0, 3, h - 3 - s );
            tri.setPoint( 1, 3, h - 3 );
            tri.setPoint( 2, 3 + s, h - 3 );
            break;
        case 3: // lower right
            tri.setPoint( 0, w - 3 - s, h - 3 );
            tri.setPoint( 1, w - 3, h - 3 );
            tri.setPoint( 2, w - 3, h - 3 - s );
            break;
        default:
            return;
    }

    p->save();
    p->setPen( fg );
    p->setBrush( fg );
    p->drawPolygon( tri );
    p->restore();
}

KonqFileTip::KonqFileTip( TQScrollView* parent )
  : TQFrame( nullptr, nullptr, (WFlags)(WStyle_Customize | WStyle_NoBorder | WStyle_Tool | WStyle_StaysOnTop | WX11BypassWM) ),
    m_on( false ),
    m_preview( false ),
    m_filter( false ),
    m_corner( 0 ),
    m_num( 0 ),
    m_view( parent ),
    m_item( nullptr ),
    m_previewJob( nullptr )
{
    m_iconLabel = new TQLabel(this);
    m_textLabel = new TQLabel(this);
    m_textLabel->setAlignment(TQt::AlignAuto | TQt::AlignTop);

    TQGridLayout* layout = new TQGridLayout(this, 1, 2, 8, 0);
    layout->addWidget(m_iconLabel, 0, 0);
    layout->addWidget(m_textLabel, 0, 1);
    layout->setResizeMode(TQLayout::Fixed);

    // Window background + foreground from the application/style palette.
    // Keep a plain black 1px box frame so the X11 drop-shadow outline works.
    applyWindowTipPalette( this, m_textLabel, m_iconLabel );
    setMargin( 1 );
    setFrameStyle( TQFrame::Plain | TQFrame::Box );
    setLineWidth( 1 );
    setMidLineWidth( 0 );

    m_timer = new TQTimer(this);

    hide();
}

KonqFileTip::~KonqFileTip()
{
   if ( m_previewJob ) {
        m_previewJob->kill();
        m_previewJob = nullptr;
    }
}

void KonqFileTip::setPreview(bool on)
{
    m_preview = on;
    if(on)
        m_iconLabel->show();
    else
        m_iconLabel->hide();
}

void KonqFileTip::setOptions( bool on, bool preview, int num )
{
    setPreview(preview);
    m_on = on;
    m_num = num;
}

void KonqFileTip::setItem( KFileItem *item, const TQRect &rect, const TQPixmap *pixmap )
{
    hideTip();

    if (!m_on) return;

    if ( m_previewJob ) {
        m_previewJob->kill();
        m_previewJob = nullptr;
    }

    m_rect = rect;
    m_item = item;

    if ( m_item ) {
        if (m_preview) {
            if ( pixmap )
              m_iconLabel->setPixmap( *pixmap );
            else
              m_iconLabel->setPixmap( TQPixmap() );
        }

        // Don't start immediately, because the user could move the mouse over another item
        // This avoids a quick sequence of started preview-jobs
        m_timer->disconnect( this );
        connect(m_timer, TQ_SIGNAL(timeout()), this, TQ_SLOT(startDelayed()));
        m_timer->start( 300, true );
    }
}

void KonqFileTip::reposition()
{
    if ( m_rect.isEmpty() || !m_view || !m_view->viewport() ) return;

    TQRect rect = m_rect;
    TQPoint off = m_view->viewport()->mapToGlobal( m_view->contentsToViewport( rect.topRight() ) );
    rect.moveTopRight( off );

    TQPoint pos = rect.center();
    // m_corner:
    // 0: upperleft
    // 1: upperright
    // 2: lowerleft
    // 3: lowerright
    // 4+: none
    m_corner = 0;
    // should the tooltip be shown to the left or to the right of the ivi ?
    TQRect desk = TDEGlobalSettings::desktopGeometry(rect.center());
    if (rect.center().x() + width() > desk.right())
    {
        // to the left
        if (pos.x() - width() < 0) {
            pos.setX(0);
            m_corner = 4;
        } else {
            pos.setX( pos.x() - width() );
            m_corner = 1;
        }
    }
    // should the tooltip be shown above or below the ivi ?
    if (rect.bottom() + height() > desk.bottom())
    {
        // above
        pos.setY( rect.top() - height() );
        m_corner += 2;
    }
    else pos.setY( rect.bottom() + 1 );

    move( pos );
    update();
}

void KonqFileTip::gotPreview( const KFileItem* item, const TQPixmap& pixmap )
{
    m_previewJob = nullptr;
    if (item != m_item) return;

    m_iconLabel -> setPixmap(pixmap);
}

void KonqFileTip::gotPreviewResult()
{
    m_previewJob = nullptr;
}

void KonqFileTip::drawContents( TQPainter *p )
{
    if (m_corner >= 4) {  // 4 is empty, so don't draw anything
        TQFrame::drawContents( p );
        return;
    }

    // Arrow uses window foreground (text colour), not the black frame colour.
    const TQColor fg = TQToolTip::palette().active().foreground();
    drawCornerArrow( p, m_corner, width(), height(), fg );

    TQFrame::drawContents( p );
}

void KonqFileTip::setFilter( bool enable )
{
    if ( enable == m_filter ) return;

    if ( enable ) {
        tdeApp->installEventFilter( this );
        TQApplication::setGlobalMouseTracking( true );
    }
    else {
        TQApplication::setGlobalMouseTracking( false );
        tdeApp->removeEventFilter( this );
    }
    m_filter = enable;
}

void KonqFileTip::showTip()
{
    TQString text = m_item->getToolTipText(m_num);

    if ( text.isEmpty() ) return;

    // Re-sync to current window palette (style may have changed colours).
    applyWindowTipPalette( this, m_textLabel, m_iconLabel );

    // getToolTipText() hard-codes <font color="black">; replace with window text.
    const TQColor winFg = TQToolTip::palette().active().foreground();
    text = recolorTipHtml( text, winFg );
    m_textLabel->setPaletteForegroundColor( winFg );

    m_timer->disconnect( this );
    connect(m_timer, TQ_SIGNAL(timeout()), this, TQ_SLOT(hideTip()));
    m_timer->start( 15000, true );

    m_textLabel->setText( text );

    setFilter( true );

    reposition();
    show();
}

void KonqFileTip::hideTip()
{
    m_timer->stop();
    setFilter( false );
    if ( isShown() && m_view && m_view->viewport() &&
         (m_view->horizontalScrollBar()->isShown() || m_view->verticalScrollBar()->isShown()) )
      m_view->viewport()->update();
    hide();
}
void KonqFileTip::startDelayed()
{
    if ( m_preview ) {
        KFileItemList oneItem;
        oneItem.append( m_item );

        m_previewJob = TDEIO::filePreview( oneItem, 256, 256, 64, 70, true, true, nullptr);
        connect( m_previewJob, TQ_SIGNAL( gotPreview( const KFileItem *, const TQPixmap & ) ),
                 this, TQ_SLOT( gotPreview( const KFileItem *, const TQPixmap & ) ) );
        connect( m_previewJob, TQ_SIGNAL( result( TDEIO::Job * ) ),
                 this, TQ_SLOT( gotPreviewResult() ) );
    }

    m_timer->disconnect( this );
    connect(m_timer, TQ_SIGNAL(timeout()), this, TQ_SLOT(showTip()));
    m_timer->start( 400, true );
}

void KonqFileTip::resizeEvent( TQResizeEvent* event )
{
    TQFrame::resizeEvent(event);
    reposition();
}

bool KonqFileTip::eventFilter( TQObject *, TQEvent *e )
{
    switch ( e->type() )
    {
        case TQEvent::Leave:
        case TQEvent::MouseButtonPress:
        case TQEvent::MouseButtonRelease:
        case TQEvent::KeyPress:
        case TQEvent::KeyRelease:
        case TQEvent::FocusIn:
        case TQEvent::FocusOut:
        case TQEvent::Wheel:
            hideTip();
        default: break;
    }

    return false;
}

#include "konq_filetip.moc"
