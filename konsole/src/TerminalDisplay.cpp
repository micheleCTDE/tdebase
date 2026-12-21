/*
    This file is part of Konsole, an X terminal.
    Copyright (C) 1997,1998 by Lars Doelle <lars.doelle@on-line.de>

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program; if not, write to the Free Software
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA
    02110-1301  USA.
*/

/*! \class TerminalDisplay

    \brief Visible screen contents

   This class is responsible to map the `image' of a terminal emulation to the
   display. All the dependency of the emulation to a specific GUI or toolkit is
   localized here. Further, this widget has no knowledge about being part of an
   emulation, it simply work within the terminal emulation framework by exposing
   size and key events and by being ordered to show a new image.

   <ul>
   <li> The internal image has the size of the widget (evtl. rounded up)
   <li> The external image used in setImage can have any size.
   <li> (internally) the external image is simply copied to the internal
        when a setImage happens. During a resizeEvent no painting is done
        a paintEvent is expected to follow anyway.
   </ul>

   \sa Screen \sa Emulation
*/

/* FIXME:
   - 'm_image' may also be used uninitialized (it isn't in fact) in resizeEvent
   - 'm_fontAscent' not used in mouse events
   - add destructor
*/

/* TODO
   - evtl. be sensitive to `paletteChange' while using default colors.
   - set different 'rounding' styles? I.e. have a mode to show clipped
     chars?
*/

#include "config.h"
#include "Screen.h"
#include "TerminalDisplay.h"
#include "konsole_wcwidth.h"

#include <tqapplication.h>
#include <tqpainter.h>
#include <tqclipboard.h>
#include <tqstyle.h>
#include <tqfile.h>
#include <tqdragobject.h>
#include <tqlayout.h>
#include <tqregexp.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <ctype.h>
#include <sys/stat.h>

#include <assert.h>

#include <krun.h>
#include <kcursor.h>
#include <kdebug.h>
#include <tdelocale.h>
#include <knotifyclient.h>
#include <tdeglobalsettings.h>
#include <tdeshortcut.h>
#include <kurldrag.h>
#include <tdeio/netaccess.h>
#include <tqlabel.h>
#include <tqtimer.h>

#ifndef loc
#define loc(X,Y) ((Y)*m_columns+(X))
#endif

#define SCRWIDTH 16 // width of the scrollbar

#define yMouseScroll 1

#define REPCHAR   "ABCDEFGHIJKLMNOPQRSTUVWXYZ" \
                  "abcdefghijklmnopqrstuvwxyz" \
                  "0123456789./+@"

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                   Font                                    */
/*                                                                           */
/* ------------------------------------------------------------------------- */

/*
   The VT100 has 32 special graphical characters. The usual vt100 extended
   xterm fonts have these at 0x00..0x1f.

   QT's iso mapping leaves 0x00..0x7f without any changes. But the graphicals
   come in here as proper unicode characters.

   We treat non-iso10646 fonts as VT100 extended and do the requiered mapping
   from unicode to 0x00..0x1f. The remaining translation is then left to the
   QCodec.
*/

static inline bool isLineChar(TQ_UINT16 c) { return ((c & 0xFF80) == 0x2500);}

unsigned short vt100_graphics[32] =
{ // 0/8     1/9    2/10    3/11    4/12    5/13    6/14    7/15
  0x0020, 0x25C6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0,
  0x00b1, 0x2424, 0x240b, 0x2518, 0x2510, 0x250c, 0x2514, 0x253c,
  0xF800, 0xF801, 0x2500, 0xF803, 0xF804, 0x251c, 0x2524, 0x2534,
  0x252c, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00b7
};

extern bool argb_visual; // declared in main.cpp and konsole_part.cpp

namespace Konsole
{

static int mouseButton(int button, TQt::ButtonState state)
{
  if (button == 4)
    button = 64;
  else if (button == 5)
    button = 65;

  if (state & TQt::ShiftButton)
    button |= 4;
  if (state & (TQt::AltButton | TQt::MetaButton))
    button |= 8;
  if (state & TQt::ControlButton)
    button |= 16;

  return button;
}

bool draw_translucent_background_colors = false;	// FIXME move to a GUI configuration setting

// scroll increment used when dragging selection at top/bottom of window.

// static
bool TerminalDisplay::s_antialiasText = true;
bool TerminalDisplay::s_standalone = false;

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                Colors                                     */
/*                                                                           */
/* ------------------------------------------------------------------------- */

//FIXME: the default color table is in session.C now.
//       We need a way to get rid of this one, here.
static const ColorEntry base_color_table[TABLE_COLORS] =
// The following are almost IBM standard color codes, with some slight
// gamma correction for the dim colors to compensate for bright X screens.
// It contains the 8 ansiterm/xterm colors in 2 intensities.
{
  // Fixme: could add faint colors here, also.
  // normal
  ColorEntry(TQColor(0x00,0x00,0x00), 0, 0 ), ColorEntry( TQColor(0xB2,0xB2,0xB2), 1, 0 ), // Dfore, Dback
  ColorEntry(TQColor(0x00,0x00,0x00), 0, 0 ), ColorEntry( TQColor(0xB2,0x18,0x18), 0, 0 ), // Black, Red
  ColorEntry(TQColor(0x18,0xB2,0x18), 0, 0 ), ColorEntry( TQColor(0xB2,0x68,0x18), 0, 0 ), // Green, Yellow
  ColorEntry(TQColor(0x18,0x18,0xB2), 0, 0 ), ColorEntry( TQColor(0xB2,0x18,0xB2), 0, 0 ), // Blue,  Magenta
  ColorEntry(TQColor(0x18,0xB2,0xB2), 0, 0 ), ColorEntry( TQColor(0xB2,0xB2,0xB2), 0, 0 ), // Cyan,  White
  // intensiv
  ColorEntry(TQColor(0x00,0x00,0x00), 0, 1 ), ColorEntry( TQColor(0xFF,0xFF,0xFF), 1, 0 ),
  ColorEntry(TQColor(0x68,0x68,0x68), 0, 0 ), ColorEntry( TQColor(0xFF,0x54,0x54), 0, 0 ),
  ColorEntry(TQColor(0x54,0xFF,0x54), 0, 0 ), ColorEntry( TQColor(0xFF,0xFF,0x54), 0, 0 ),
  ColorEntry(TQColor(0x54,0x54,0xFF), 0, 0 ), ColorEntry( TQColor(0xFF,0x54,0xFF), 0, 0 ),
  ColorEntry(TQColor(0x54,0xFF,0xFF), 0, 0 ), ColorEntry( TQColor(0xFF,0xFF,0xFF), 0, 0 )
};

/* Note that we use ANSI color order (bgr), while IBMPC color order is (rgb)

   Code        0       1       2       3       4       5       6       7
   ----------- ------- ------- ------- ------- ------- ------- ------- -------
   ANSI  (bgr) Black   Red     Green   Yellow  Blue    Magenta Cyan    White
   IBMPC (rgb) Black   Blue    Green   Cyan    Red     Magenta Yellow  White
*/

void TerminalDisplay::setDefaultBackColor(const TQColor& color)
{
  m_defaultBgColor = color;
  if (tqAlpha(m_blendColor) != 0xff && !backgroundPixmap())
    setBackgroundColor(getDefaultBackColor());
}

TQColor TerminalDisplay::getDefaultBackColor()
{
  if (m_defaultBgColor.isValid())
    return m_defaultBgColor;
  return m_colorTable[DEFAULT_BACK_COLOR].m_color;
}

const ColorEntry* TerminalDisplay::colorTable() const
{
  return m_colorTable;
}

void TerminalDisplay::setColorTable(const ColorEntry table[])
{
  for (int i = 0; i < TABLE_COLORS; i++) m_colorTable[i] = table[i];
  const TQPixmap* pm = backgroundPixmap();
  if (!pm)
  {
    if (!argb_visual || (tqAlpha(m_blendColor) == 0xff))
      setBackgroundColor(getDefaultBackColor());
    else
    {
      float alpha = tqAlpha(m_blendColor) / 255.;
      int pixel = tqAlpha(m_blendColor) << 24 |
                  int(tqRed(m_blendColor) * alpha) << 16 |
                  int(tqGreen(m_blendColor) * alpha) << 8  |
                  int(tqBlue(m_blendColor) * alpha);
      setBackgroundColor(TQColor(m_blendColor, pixel));
    }
  }
  update();
}

//FIXME: add backgroundPixmapChanged.

void TerminalDisplay::fontChange(const TQFont &)
{
  TQFontMetrics fm(font());
  m_fontHeight = fm.height() + m_lineSpacing;

  // waba TerminalDisplay 1.123:
  // "Base character width on widest ASCII character. This prevents too wide
  //  characters in the presence of double wide (e.g. Japanese) characters."
  // Get the width from representative normal width characters
  m_fontWidth = tqRound((double)fm.width(REPCHAR)/(double)strlen(REPCHAR));

  m_fixedFont = true;
  int fw = fm.width(REPCHAR[0]);
  for(unsigned int i=1; i< strlen(REPCHAR); i++){
    if (fw != fm.width(REPCHAR[i])){
      m_fixedFont = false;
      break;
  }
  }

  if (m_fontWidth>200) // don't trust unrealistic value, fallback to TQFontMetrics::maxWidth()
    m_fontWidth=fm.maxWidth();
  if (m_fontWidth<1)
    m_fontWidth=1;

  m_fontAscent = fm.ascent();
//printf("font: %s\n", font().toString().latin1());
//printf("fixed: %s\n", font().fixedPitch() ? "yes" : "no");
//printf("m_fixedFont: %d\n", m_fixedFont);
//printf("m_fontHeight: %d\n",m_fontHeight);
//printf("m_fontWidth: %d\n",m_fontWidth);
//printf("fw: %d\n",fw);
//printf("m_fontAscent: %d\n",m_fontAscent);
//printf("rawname: %s\n",font().rawName().ascii());

/*
#if defined(Q_CC_GNU)
#warning TODO: Review/fix vt100 extended font-mapping
#endif
*/

  emit changedFontMetricSignal( m_fontHeight, m_fontWidth );
  propagateSize();
  update();
}

void TerminalDisplay::increaseFontSize(void) {
    TQFont f = getVTFont();
    f.setPointSize( f.pointSize() + 1 );
    setVTFont( f );
}

void TerminalDisplay::decreaseFontSize(void) {
    TQFont f = getVTFont();
    if ( f.pointSize() < 6 ) return;      // A minimum size
    f.setPointSize( f.pointSize() - 1 );
    setVTFont( f );
}

void TerminalDisplay::setVTFont(const TQFont& f)
{
  TQFont font = f;

  // the font must be small enough to allow at least one line and one character of text to fit 
  // on screen
  TQFontMetrics metrics(f);
  if ( metrics.height() < height() && metrics.maxWidth() < width() )
  {
    if (!s_antialiasText)
        font.setStyleStrategy( TQFont::NoAntialias );
    TQFrame::setFont(font);
    fontChange(font);
  }
}

void TerminalDisplay::setFont(const TQFont &)
{
  // ignore font change request if not coming from konsole itself
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                         Constructor / Destructor                          */
/*                                                                           */
/* ------------------------------------------------------------------------- */

TerminalDisplay::TerminalDisplay(TQWidget *parent, const char *name)
:TQFrame(parent,name,TQt::WNoAutoErase)
,m_fontHeight(1)
,m_fontWidth(1)
,m_fontAscent(1)
,m_screenIndex(0)
,m_screen(nullptr)
,m_lines(1)
,m_columns(1)
,m_contentHeight(1)
,m_contentWidth(1)
,m_image(nullptr)
,m_resizing(false)
,m_showTerminalSizeHint(false)
,m_terminalSizeStartup(true)
,m_bidiEnabled(false)
,m_bracketedPasteMode(false)
,m_actSel(0)
,m_wordSelectionMode(false)
,m_lineSelectionMode(false)
,m_preserveLineBreaks(true)
,m_columnSelectionMode(false)
,m_scrollBarPosition(SCRNONE)
,m_wordCharacters(":@-./_~")
,m_bellMode(BELLSYSTEM)
,m_textBlinking(false)
,m_cursorBlinking(false)
,m_allowBlinkingCursor(false)
,m_ctrlRequiredForDrag(false)
,m_cutToBeginningOfLine(false)
,m_isBlinkEvent(false)
,m_isPrinting(false)
,m_printerFriendly(false)
,m_printerBold(false)
,m_isFixedSize(false)
,m_drop(nullptr)
,m_possibleTripleClick(false)
,m_resizeWidget(nullptr)
,m_resizeLabel(nullptr)
,m_resizeTimer(nullptr)
,m_lineSpacing(0)
,m_colorsSwapped(false)
,m_rimX(1)
,m_rimY(1)
,m_imPreeditText(TQString::null)
,m_imPreeditLength(0)
,m_imStart(0)
,m_imStartLine(0)
,m_imEnd(0)
,m_imSelStart(0)
,m_imSelEnd(0)
,m_cursorLine(0)
,m_cursorCol(0)
,m_isIMEdit(false)
,m_isIMSel(false)
,m_blendColor(tqRgba(0,0,0,0xff))
{
  // The offsets are not yet calculated.
  // Do not calculate these too often to be more smoothly when resizing
  // konsole in opaque mode.
  m_contentTop = m_contentLeft = 1;

  m_clipboard = TQApplication::clipboard();
  TQObject::connect( (TQObject*)m_clipboard, TQ_SIGNAL(selectionChanged()),
                    this, TQ_SLOT(onClearSelection()) );

  m_scrollBar = new TQScrollBar(this);
  m_scrollBar->setCursor( TQt::arrowCursor );
  connect(m_scrollBar, TQ_SIGNAL(valueChanged(int)), this, TQ_SLOT(scrollBarValueChanged(int)));

  m_blinkTextTimer   = new TQTimer(this);
  connect(m_blinkTextTimer, TQ_SIGNAL(timeout()), this, TQ_SLOT(blinkTextEvent()));
  m_blinkCursorTimer   = new TQTimer(this);
  connect(m_blinkCursorTimer, TQ_SIGNAL(timeout()), this, TQ_SLOT(blinkCursorEvent()));

  setUsesMouseTracking(true);
  setColorTable(base_color_table); // init color table

  tqApp->installEventFilter( this ); //FIXME: see below
  KCursor::setAutoHideCursor( this, true );

  // Init DnD ////////////////////////////////////////////////////////////////
  setAcceptDrops(true); // attempt
  m_dragInfo.state = diNone;

  setFocusPolicy( TQWidget::WheelFocus );

  // im
  setInputMethodEnabled(true);

  if (!argb_visual)
  {
    // Looks better at startup with KRootPixmap based pseudo-transparancy
    setBackgroundMode(NoBackground);
  }
}

//FIXME: make proper destructor
// Here's a start (David)
TerminalDisplay::~TerminalDisplay()
{
  tqApp->removeEventFilter( this );
  if (m_image) free(m_image);
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                             Display Operations                            */
/*                                                                           */
/* ------------------------------------------------------------------------- */

/**
 A table for emulating the simple (single width) unicode drawing chars.
 It represents the 250x - 257x glyphs. If it's zero, we can't use it.
 if it's not, it's encoded as follows: imagine a 5x5 grid where the points are numbered
 0 to 24 left to top, top to bottom. Each point is represented by the corresponding bit.

 Then, the pixels basically have the following interpretation:
 _|||_
 -...-
 -...-
 -...-
 _|||_

where _ = none
      | = vertical line.
      - = horizontal line.
 */


enum LineEncode
{
    TopL  = (1<<1),
    TopC  = (1<<2),
    TopR  = (1<<3),

    LeftT = (1<<5),
    Int11 = (1<<6),
    Int12 = (1<<7),
    Int13 = (1<<8),
    RightT = (1<<9),

    LeftC = (1<<10),
    Int21 = (1<<11),
    Int22 = (1<<12),
    Int23 = (1<<13),
    RightC = (1<<14),

    LeftB = (1<<15),
    Int31 = (1<<16),
    Int32 = (1<<17),
    Int33 = (1<<18),
    RightB = (1<<19),

    BotL  = (1<<21),
    BotC  = (1<<22),
    BotR  = (1<<23)
};

#include "linefont.h"

static void drawLineChar(TQPainter& paint, int x, int y, int w, int h, uchar code)
{
    //Calculate cell midpoints, end points.
    int cx = x + w/2;
    int cy = y + h/2;
    int ex = x + w - 1;
    int ey = y + h - 1;

    TQ_UINT32 toDraw = LineChars[code];

    //Top lines:
    if (toDraw & TopL)
        paint.drawLine(cx-1, y, cx-1, cy-2);
    if (toDraw & TopC)
        paint.drawLine(cx, y, cx, cy-2);
    if (toDraw & TopR)
        paint.drawLine(cx+1, y, cx+1, cy-2);

    //Bot lines:
    if (toDraw & BotL)
        paint.drawLine(cx-1, cy+2, cx-1, ey);
    if (toDraw & BotC)
        paint.drawLine(cx, cy+2, cx, ey);
    if (toDraw & BotR)
        paint.drawLine(cx+1, cy+2, cx+1, ey);

    //Left lines:
    if (toDraw & LeftT)
        paint.drawLine(x, cy-1, cx-2, cy-1);
    if (toDraw & LeftC)
        paint.drawLine(x, cy, cx-2, cy);
    if (toDraw & LeftB)
        paint.drawLine(x, cy+1, cx-2, cy+1);

    //Right lines:
    if (toDraw & RightT)
        paint.drawLine(cx+2, cy-1, ex, cy-1);
    if (toDraw & RightC)
        paint.drawLine(cx+2, cy, ex, cy);
    if (toDraw & RightB)
        paint.drawLine(cx+2, cy+1, ex, cy+1);

    //Intersection points.
    if (toDraw & Int11)
        paint.drawPoint(cx-1, cy-1);
    if (toDraw & Int12)
        paint.drawPoint(cx, cy-1);
    if (toDraw & Int13)
        paint.drawPoint(cx+1, cy-1);

    if (toDraw & Int21)
        paint.drawPoint(cx-1, cy);
    if (toDraw & Int22)
        paint.drawPoint(cx, cy);
    if (toDraw & Int23)
        paint.drawPoint(cx+1, cy);

    if (toDraw & Int31)
        paint.drawPoint(cx-1, cy+1);
    if (toDraw & Int32)
        paint.drawPoint(cx, cy+1);
    if (toDraw & Int33)
        paint.drawPoint(cx+1, cy+1);

}

void TerminalDisplay::drawCharacters(TQPainter &paint, int x, int y,
                             TQString& str, const Character *attr)
{
  TQString drawstr;
  unsigned int nc=0;
  int w;
  for(unsigned int i=0;i<str.length();i++)
  {
    drawstr = str.at(i);
    // Add double of the width if next c is 0;
    if ((attr+nc+1)->m_character) // This may access m_image[m_imageSize] See makeImage()
    {
      w = m_fontWidth;
      nc++;
    }
    else
    {
      w = m_fontWidth*2;
      nc+=2;
    }

    //Check for line-drawing char
    if (isLineChar(drawstr[0].unicode()))
    {
        uchar code = drawstr[0].cell();
        if (LineChars[code])
        {
            drawLineChar(paint, x, y, w, m_fontHeight, code);
            x += w;
            continue;
        }
    }

    paint.drawText(x,y, w, m_fontHeight, TQt::AlignHCenter | TQt::DontClip, drawstr, -1);
    x += w;
  }
}


/*!
    attributed string draw primitive
*/

void TerminalDisplay::drawTextFragment(TQPainter &paint, TQRect rect,
                           TQString& str, const Character *attr, bool pm, bool clear)
{
  int a = m_fontAscent + m_lineSpacing / 2;
  TQColor fColor = m_printerFriendly ? TQt::black : attr->m_fgColor.color(m_colorTable);
  TQColor bColor = attr->m_bgColor.color(m_colorTable);
  TQString drawstr;

  if ((attr->m_rendition & RE_CURSOR) && !m_isPrinting)
    m_cursorRect = rect;

  // Paint background
  if (!m_printerFriendly)
  {
    if (attr->isTransparent(m_colorTable))
    {
      if (pm)
        paint.setBackgroundMode( TQt::TransparentMode );
      if (clear || (m_textBlinking && (attr->m_rendition & RE_BLINK))) {
        erase(rect);
      }
    }
    else
    {
      if (pm || clear || (m_textBlinking && (attr->m_rendition & RE_BLINK)) ||
          (attr->m_bgColor == CharacterColor(COLOR_SPACE_DEFAULT, m_colorsSwapped ? DEFAULT_FORE_COLOR : DEFAULT_BACK_COLOR)) )
      {
        // draw background colors with 75% opacity
        if ( draw_translucent_background_colors && argb_visual && tqAlpha(m_blendColor) < 0xff )
        {
          TQRgb col = bColor.rgb();

          TQ_UINT8 salpha = 192;
          TQ_UINT8 dalpha = 255 - salpha;

          int a, r, g, b;
          a = TQMIN( (tqAlpha (col) * salpha) / 255 + (tqAlpha (m_blendColor) * dalpha) / 255, 255 );
          r = TQMIN( (tqRed   (col) * salpha) / 255 + (tqRed   (m_blendColor) * dalpha) / 255, 255 );
          g = TQMIN( (tqGreen (col) * salpha) / 255 + (tqGreen (m_blendColor) * dalpha) / 255, 255 );
          b = TQMIN( (tqBlue  (col) * salpha) / 255 + (tqBlue  (m_blendColor) * dalpha) / 255, 255 );

          col = a << 24 | r << 16 | g << 8 | b;
          int pixel = a << 24 | (r * a / 255) << 16 | (g * a / 255) << 8 | (b * a / 255);

          paint.fillRect(rect, TQColor(col, pixel));
        }
        else
          paint.fillRect(rect, bColor);
      }
    }

    TQString tmpStr = str.simplifyWhiteSpace();
    if ( m_isIMEdit && !tmpStr.isEmpty() ) { // imput method edit area background color
      TQRect tmpRect = rect;
      if ( str != m_imPreeditText ) {  // ugly hack
        tmpRect.setLeft( tmpRect.left() + m_fontWidth );
        tmpRect.setWidth( tmpRect.width() + m_fontWidth );
      }

      paint.fillRect( tmpRect, TQt::darkCyan );  // currently use hard code color
    }

    if ( m_isIMSel && !tmpStr.isEmpty() ) { // imput method selection background color
      int x = rect.left() + ( m_fontWidth * (m_imSelStart - m_imStart) );
      int y = rect.top();
      int w = m_fontWidth * (m_imSelEnd - m_imSelStart);
      int h = m_fontHeight;

      TQRect tmpRect = TQRect( x, y, w, h );
      if ( str != m_imPreeditText ) {  // ugly hack
        tmpRect.setLeft( tmpRect.left() + m_fontWidth );
        tmpRect.setWidth( tmpRect.width() + m_fontWidth );
      }

      paint.fillRect( tmpRect, TQt::darkGray );   // currently use hard code color
    }
  }

  // Paint cursor
  if ((attr->m_rendition & RE_CURSOR) && !m_isPrinting) {
    paint.setBackgroundMode( TQt::TransparentMode );
    int h = m_fontHeight - m_lineSpacing;
    TQRect r(rect.x(),rect.y()+m_lineSpacing/2,rect.width(),h);
    if (hasFocus())
    {
       if (!m_cursorBlinking)
       {
          paint.fillRect(r, fColor);
          fColor = bColor;
       }
    }
    else
    {
       paint.setPen(fColor);
       paint.drawRect(r);
    }
  }

  if (!(m_textBlinking && (attr->m_rendition & RE_BLINK)))
  {
    // ### Disabled for now, since it causes problems with characters
    // that use the full width and/or height of the character cells.
    //bool shadow = ( !m_isPrinting && tqAlpha(m_blendColor) < 0xff
    //		    && tqGray( fColor.rgb() ) > 64 );
    bool shadow = false;
    paint.setPen(fColor);
    int x = rect.x();
    
    if (attr->isBold(m_colorTable) && m_printerBold)
    {
      // When printing we use a bold font for bold
      paint.save();
      TQFont f = font();
      f.setBold(true);
      paint.setFont(f);
    }

    if(!m_fixedFont)
    {
      // The meaning of y differs between different versions of TQPainter::drawText!!
      int y = rect.y(); // top of rect

      if ( shadow ) {
        paint.setPen( TQt::black );
        drawCharacters(paint, x+1, y+1, str, attr);
        paint.setPen(fColor);
      }

      drawCharacters(paint, x, y, str, attr);
    }
    else
    {
      // The meaning of y differs between different versions of TQPainter::drawText!!
      int y = rect.y()+a; // baseline

      if ( shadow ) {
        paint.setPen( TQt::black );
        paint.drawText(x+1,y+1, str, -1, m_bidiEnabled ? TQPainter::Auto : TQPainter::LTR );
        paint.setPen(fColor);
      }

      paint.drawText(x,y, str, -1, m_bidiEnabled ? TQPainter::Auto : TQPainter::LTR );
    }

    if (attr->isBold(m_colorTable) && m_isPrinting)
    {
      // When printing we use a bold font for bold
      paint.restore();
    }

    if ( attr->isBold(m_colorTable) && !m_printerBold)
    {
      paint.setClipRect(rect);
      // On screen we use overstrike for bold
      paint.setBackgroundMode( TQt::TransparentMode );
      int x = rect.x()+1;
      if(!m_fixedFont)
      {
        // The meaning of y differs between different versions of TQPainter::drawText!!
        int y = rect.y(); // top of rect
        drawCharacters(paint, x, y, str, attr);
      }
      else
      {
        // The meaning of y differs between different versions of TQPainter::drawText!!
        int y = rect.y()+a; // baseline
        if (m_bidiEnabled)
          paint.drawText(x,y, str, -1);
        else
          paint.drawText(x,y, str, -1, TQPainter::LTR);
      }
      paint.setClipping(false);
    }
    if (attr->m_rendition & RE_UNDERLINE)
    {
      TQColor ulColor;
      if (m_printerFriendly)
      {
        ulColor = TQt::black;
      }
      else if (attr->m_ulColor.isValid())
      {
        ulColor = attr->m_ulColor.color(m_colorTable);
      }
      else
      {
        ulColor = fColor;
      }
      paint.setPen(ulColor);
      paint.drawLine(rect.left(), rect.y()+a+1,
                     rect.right(),rect.y()+a+1 );
    }
  }
}

/*!
    Set XIM Position
*/
void TerminalDisplay::setCursorPos(const int curx, const int cury)
{
    TQPoint tL  = contentsRect().topLeft();
    int    tLx = tL.x();
    int    tLy = tL.y();

    int xpos, ypos;
    ypos = m_contentTop + tLy + m_fontHeight*(cury-1) + m_fontAscent;
    xpos = m_contentLeft + tLx + m_fontWidth*curx;
    /* The hasFocus() check is to avoid crashes in QXIMInputContext on some systems.
    See http://lists.kde.org/?l=kde-core-devel&m=115770546313922&w=2 . */
    if (hasFocus())
      setMicroFocusHint(xpos, ypos, 0, m_fontHeight);
    // fprintf(stderr, "x/y = %d/%d\txpos/ypos = %d/%d\n", curx, cury, xpos, ypos);
    m_cursorLine = cury;
    m_cursorCol = curx;
}

/*!
    The image can only be set completely.

    The size of the new image may or may not match the size of the widget.
*/

void TerminalDisplay::setImage(const Character* const newimg, int lines, int columns)
{
  if (!m_image)
     updateImageSize(); // Create image

  int y,x,len;
  const TQPixmap* pm = backgroundPixmap();
  TQPainter paint;
  setUpdatesEnabled(false);
  paint.begin( this );

  TQPoint tL  = contentsRect().topLeft();
  int    tLx = tL.x();
  int    tLy = tL.y();
  m_hasTextBlinker = false;

  CharacterColor cf;       // undefined
  CharacterColor cb;       // undefined
  CharacterColor cu;       // undefined
  int   cr  = -1; // undefined

  int lins = TQMIN(this->m_lines,  TQMAX(0,lines  ));
  int cols = TQMIN(this->m_columns,TQMAX(0,columns));
  TQChar *disstrU = new TQChar[cols];
  char *dirtyMask = (char *) malloc(cols+2);

//{ static int cnt = 0; printf("setImage %d\n",cnt++); }
  for (y = 0; y < lins; y++)
  {
    const Character*       lcl = &m_image[y*this->m_columns];
    const Character* const ext = &newimg[y*columns];

    // The dirty mask indicates which characters need repainting. We also
    // mark surrounding neighbours dirty, in case the character exceeds
    // its cell boundaries
    memset(dirtyMask, 0, cols+2);
    // Two extra so that we don't have to have to care about start and end conditions
    for (x = 0; x < cols; x++)
    {
      if ( ( m_imPreeditLength>0 &&
              ( ( m_imStartLine==y && m_imStart<m_imEnd && x>m_imStart && x<m_imEnd ) ||
                ( m_imSelStart<m_imSelEnd && x>m_imSelStart )
              )
           )
           ||
           (ext[x] != lcl[x])
         )
      {
        dirtyMask[x] = dirtyMask[x+1] = dirtyMask[x+2] = 1;
      }
    }
    dirtyMask++; // Position correctly

    if (!m_resizing) // not while resizing, we're expecting a paintEvent
    for (x = 0; x < cols; x++)
    {
      m_hasTextBlinker |= (ext[x].m_rendition & RE_BLINK);
      // Start drawing if this character or the next one differs.
      // We also take the next one into account to handle the situation
      // where characters exceed their cell width.
      if (dirtyMask[x])
      {
        TQ_UINT16 c = ext[x+0].m_character;
        if ( !c )
            continue;
        int p = 0;
        disstrU[p++] = c; //fontMap(c);
        bool lineDraw = isLineChar(c);
        bool doubleWidth = (ext[x+1].m_character == 0);
        cr = ext[x].m_rendition;
        cb = ext[x].m_bgColor;
        cu = ext[x].m_ulColor;
        if (ext[x].m_fgColor != cf) cf = ext[x].m_fgColor;
        int lln = cols - x;
        for (len = 1; len < lln; len++)
        {
          c = ext[x+len].m_character;
          if (!c)
            continue; // Skip trailing part of multi-col chars.

          if (ext[x+len].m_fgColor != cf || ext[x+len].m_bgColor != cb || ext[x+len].m_rendition != cr ||
              ext[x+len].m_ulColor != cu || !dirtyMask[x+len] || isLineChar(c) != lineDraw ||
              (ext[x+len+1].m_character == 0) != doubleWidth)
            break;

          disstrU[p++] = c; //fontMap(c);
        }

        TQString unistr(disstrU, p);

        // for XIM on the spot input style
        m_isIMEdit = m_isIMSel = false;
        if ( m_imStartLine == y ) {
          if ( ( m_imStart < m_imEnd ) && ( x >= m_imStart-1 ) && ( x + int( unistr.length() ) <= m_imEnd ) )
            m_isIMEdit = true;

          if ( ( m_imSelStart < m_imSelEnd ) && ( x >= m_imStart-1 ) && ( x + int( unistr.length() ) <= m_imEnd ) )
            m_isIMSel = true;
	}
        else if ( m_imStartLine < y ) {  // for word worp
          if ( ( m_imStart < m_imEnd ) )
            m_isIMEdit = true;

          if ( ( m_imSelStart < m_imSelEnd ) )
            m_isIMSel = true;
	}

        bool save_fixed_font = m_fixedFont;
        if (lineDraw)
           m_fixedFont = false;
        if (doubleWidth)
           m_fixedFont = false;
        drawTextFragment(paint,
                    TQRect(m_contentLeft+tLx+m_fontWidth*x,m_contentTop+tLy+m_fontHeight*y,m_fontWidth*len,m_fontHeight),
                    unistr, &ext[x], pm, true);
        m_fixedFont = save_fixed_font;
        x += len - 1;
      }
    }

    dirtyMask--; // Set back

    // finally, make `m_image' become `newimg'.
    memcpy((void*)lcl,(const void*)ext,cols*sizeof(Character));
  }
  drawFrame( &paint );
  paint.end();
  setUpdatesEnabled(true);
  if ( m_hasTextBlinker && !m_blinkTextTimer->isActive()) m_blinkTextTimer->start(1000); // 1000 ms
  if (!m_hasTextBlinker && m_blinkTextTimer->isActive()) { m_blinkTextTimer->stop(); m_textBlinking = false; }
  free(dirtyMask);
  delete [] disstrU;

  if (m_resizing && m_showTerminalSizeHint)
  {
     if (m_terminalSizeStartup) {
       m_terminalSizeStartup=false;
       return;
     }
     if (!m_resizeWidget)
     {
        m_resizeWidget = new TQFrame(this);
        TQFont f = TDEGlobalSettings::generalFont();
        int fs = f.pointSize();
        if (fs == -1)
           fs = TQFontInfo(f).pointSize();
        f.setPointSize((fs*3)/2);
        f.setBold(true);
        m_resizeWidget->setFont(f);
        m_resizeWidget->setFrameShape((TQFrame::Shape) (TQFrame::Box|TQFrame::Raised));
        m_resizeWidget->setMidLineWidth(4);
        TQBoxLayout *l = new TQVBoxLayout( m_resizeWidget, 10);
        m_resizeLabel = new TQLabel(i18n("Size: XXX x XXX"), m_resizeWidget);
        l->addWidget(m_resizeLabel, 1, AlignCenter);
        m_resizeWidget->setMinimumWidth(m_resizeLabel->fontMetrics().width(i18n("Size: XXX x XXX"))+20);
        m_resizeWidget->setMinimumHeight(m_resizeLabel->sizeHint().height()+20);
        m_resizeTimer = new TQTimer(this);
        connect(m_resizeTimer, TQ_SIGNAL(timeout()), m_resizeWidget, TQ_SLOT(hide()));
     }
     TQString sizeStr = i18n("Size: %1 x %2").arg(columns).arg(lines);
     m_resizeLabel->setText(sizeStr);
     m_resizeWidget->move((width()-m_resizeWidget->width())/2,
                         (height()-m_resizeWidget->height())/2+20);
     m_resizeWidget->show();
     m_resizeTimer->start(1000, true);
  }
}

void TerminalDisplay::setBlinkingCursorEnabled(bool blink)
{
  m_allowBlinkingCursor=blink;
  if (blink && !m_blinkCursorTimer->isActive()) m_blinkCursorTimer->start(1000);
  if (!blink && m_blinkCursorTimer->isActive()) {
    m_blinkCursorTimer->stop();
    if (m_cursorBlinking)
      blinkCursorEvent();
    else
      m_cursorBlinking = false;
  }
}

// paint Event ////////////////////////////////////////////////////

/*!
    The difference of this routine vs. the `setImage' is,
    that the drawing does not include a difference analysis
    between the old and the new image. Instead, the internal
    image is used and the painting bound by the PaintEvent box.
*/

void TerminalDisplay::paintEvent( TQPaintEvent* pe )
{
  const TQPixmap* pm = backgroundPixmap();
  TQPainter paint;
  setUpdatesEnabled(false);
  paint.begin( this );
  paint.setBackgroundMode( TQt::TransparentMode );

  // Note that the actual widget size can be slightly larger
  // that the image (the size is truncated towards the smaller
  // number of characters in `resizeEvent'. The paint rectangle
  // can thus be larger than the image, but less then the size
  // of one character.

  TQRect rect = pe->rect().intersect(contentsRect());

  drawTerminalContents(paint, rect, pm);

  drawFrame( &paint );

  // Since we're using TQt::WNoAutoErase, we have to make sure that
  // every single pixel is painted by the paint event.
  // To do this, we must figure out which pixels are left in the
  // area between the terminal m_image and the frame border.

  // Calculate the contents rect excluding scroll bar.
  TQRect innerRect = contentsRect();
  if( m_scrollBarPosition != SCRNONE )
    innerRect.setWidth( innerRect.width() - m_scrollBar->width() );

  innerRect.setWidth( innerRect.width() + 3 );
  innerRect.setHeight( innerRect.height() );

  // Calculate the emulation rect (area needed for actual terminal contents)
  TQRect emurect( contentsRect().topLeft(), TQSize( m_columns * m_fontWidth + 2 * m_rimX, m_lines * m_fontHeight + 2 * m_rimY ));

  // Now erase() the remaining pixels on all sides of the emulation

  // Top
  TQRect er( innerRect );
  er.setBottom( emurect.top() );
  erase( er );

  // Bottom
  er.setBottom( innerRect.bottom() );
  er.setTop( emurect.bottom() );
  erase( er );

  // Left
  er.setTop( emurect.top() );
  er.setBottom( emurect.bottom() - 1 );
  er.setRight( emurect.left() );
  erase( er );

  // Right
  er.setRight( innerRect.right() );
  er.setTop( emurect.top() );
  er.setBottom( emurect.bottom() - 1 );
  er.setLeft( emurect.right() );
  erase( er );

  paint.end();
  setUpdatesEnabled(true);
}

void TerminalDisplay::printContent(TQPainter &paint, bool friendly, bool exact)
{
   bool save_fixed_font = m_fixedFont;
   bool save_blinking = m_textBlinking;
   m_fixedFont = false;
   m_textBlinking = false;
   paint.setFont(font());

   m_isPrinting = true;
   m_printerFriendly = friendly;
   m_printerBold = !exact;

   if (exact)
   {
     TQPixmap pm(contentsRect().right(), contentsRect().bottom());
     pm.fill();

     TQPainter pm_paint;
     pm_paint.begin(&pm, this);
     drawTerminalContents(pm_paint, contentsRect(), true);
     pm_paint.end();
     paint.drawPixmap(0, 0, pm);
   }
   else
   {
     drawTerminalContents(paint, contentsRect(), true);
   }

   m_printerFriendly = false;
   m_isPrinting = false;
   m_printerBold = false;

   m_fixedFont = save_fixed_font;
   m_textBlinking = save_blinking;
}

void TerminalDisplay::drawTerminalContents(TQPainter &paint, const TQRect &rect, bool pm)
{
  TQPoint tL  = contentsRect().topLeft();
  int    tLx = tL.x();
  int    tLy = tL.y();

  int lux = TQMIN(m_columns-1, TQMAX(0,(rect.left()   - tLx - m_contentLeft ) / m_fontWidth));
  int luy = TQMIN(m_lines-1,   TQMAX(0,(rect.top()    - tLy - m_contentTop  ) / m_fontHeight));
  int rlx = TQMIN(m_columns-1, TQMAX(0,(rect.right()  - tLx - m_contentLeft ) / m_fontWidth));
  int rly = TQMIN(m_lines-1,   TQMAX(0,(rect.bottom() - tLy - m_contentTop  ) / m_fontHeight));

  TQChar *disstrU = new TQChar[m_columns];
  for (int y = luy; y <= rly; y++)
  {
    TQ_UINT16 c = m_image[loc(lux,y)].m_character;
    int x = lux;
    if(!c && x)
      x--; // Search for start of multi-col char
    for (; x <= rlx; x++)
    {
      int len = 1;
      int p = 0;
      c = m_image[loc(x,y)].m_character;
      if (c)
         disstrU[p++] = c; //fontMap(c);
      bool lineDraw = isLineChar(c);
      bool doubleWidth = (m_image[loc(x,y)+1].m_character == 0);
      CharacterColor cf = m_image[loc(x,y)].m_fgColor;
      CharacterColor cb = m_image[loc(x,y)].m_bgColor;
      CharacterColor cu = m_image[loc(x,y)].m_ulColor;
      int   cr = m_image[loc(x,y)].m_rendition;
      while (x+len <= rlx &&
             m_image[loc(x+len,y)].m_fgColor == cf &&
             m_image[loc(x+len,y)].m_bgColor == cb &&
             m_image[loc(x+len,y)].m_ulColor == cu &&
             m_image[loc(x+len,y)].m_rendition == cr &&
             (m_image[loc(x+len,y)+1].m_character == 0) == doubleWidth &&
             isLineChar( c = m_image[loc(x+len,y)].m_character) == lineDraw) // Assignment!
      {
        if (c)
          disstrU[p++] = c; //fontMap(c);
        if (doubleWidth) // assert((m_image[loc(x+len,y)+1].m_character == 0)), see above if condition
          len++; // Skip trailing part of multi-column char
        len++;
      }
      if ((x+len < m_columns) && (!m_image[loc(x+len,y)].m_character))
        len++; // Adjust for trailing part of multi-column char

      if (!m_isBlinkEvent || (cr & RE_BLINK))
      {
         bool save_fixed_font = m_fixedFont;
         if (lineDraw)
            m_fixedFont = false;
         if (doubleWidth)
            m_fixedFont = false;
         TQString unistr(disstrU,p);
         drawTextFragment(paint,
                TQRect(m_contentLeft+tLx+m_fontWidth*x,m_contentTop+tLy+m_fontHeight*y,m_fontWidth*len,m_fontHeight),
                unistr, &m_image[loc(x,y)], pm, !(m_isBlinkEvent || m_isPrinting));
         m_fixedFont = save_fixed_font;
      }
      x += len - 1;
    }
  }
  delete [] disstrU;
}

void TerminalDisplay::blinkTextEvent()
{
  m_textBlinking = !m_textBlinking;
  m_isBlinkEvent = true;
  repaint(false);
  m_isBlinkEvent = false;
}

void TerminalDisplay::blinkCursorEvent()
{
  m_cursorBlinking = !m_cursorBlinking;
  repaint(m_cursorRect, true);
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                  Resizing                                 */
/*                                                                           */
/* ------------------------------------------------------------------------- */

void TerminalDisplay::resizeEvent(TQResizeEvent*)
{
  updateImageSize();
}

void TerminalDisplay::propagateSize()
{
  if (m_isFixedSize)
  {
     setSize(m_columns, m_lines);
     TQFrame::setFixedSize(sizeHint());
     parentWidget()->adjustSize();
     parentWidget()->setFixedSize(parentWidget()->sizeHint());
     return;
  }
  if (m_image)
     updateImageSize();
}

void TerminalDisplay::updateImageSize()
{
  Character* oldimg = m_image;
  int oldlin = m_lines;
  int oldcol = m_columns;
  makeImage();
  // we copy the old image to reduce flicker
  int lins = TQMIN(oldlin,m_lines);
  int cols = TQMIN(oldcol,m_columns);
  if (oldimg)
  {
    for (int lin = 0; lin < lins; lin++)
      memcpy((void*)&m_image[m_columns*lin],
             (void*)&oldimg[oldcol*lin],cols*sizeof(Character));
    free(oldimg); //FIXME: try new,delete
  }

  //NOTE: control flows from the back through the chest right into the eye.
  //      `emu' will call back via `setImage'.

  m_resizing = (oldlin!=m_lines) || (oldcol!=m_columns);
  emit changedContentSizeSignal(m_contentHeight, m_contentWidth); // expose resizeEvent
  m_resizing = false;
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                Scrollbar                                  */
/*                                                                           */
/* ------------------------------------------------------------------------- */

void TerminalDisplay::scrollBarValueChanged(int)
{
  emit changedHistoryCursor(m_scrollBar->value()); //expose
}

void TerminalDisplay::setScroll(int cursor, int slines)
{
  //kdDebug(1211)<<"TerminalDisplay::setScroll() disconnect()"<<endl;
  disconnect(m_scrollBar, TQ_SIGNAL(valueChanged(int)), this, TQ_SLOT(scrollBarValueChanged(int)));
  //kdDebug(1211)<<"TerminalDisplay::setScroll() setRange()"<<endl;
  m_scrollBar->setRange(0,slines);
  //kdDebug(1211)<<"TerminalDisplay::setScroll() setSteps()"<<endl;
  m_scrollBar->setSteps(1,m_lines);
  m_scrollBar->setValue(cursor);
  connect(m_scrollBar, TQ_SIGNAL(valueChanged(int)), this, TQ_SLOT(scrollBarValueChanged(int)));
  //kdDebug(1211)<<"TerminalDisplay::setScroll() done"<<endl;
}

void TerminalDisplay::setScrollBarPosition(int loc)
{
  if (m_scrollBarPosition == loc) return; // quickly
  m_contentTop = m_contentLeft = 1;
  m_scrollBarPosition = loc;
  if (m_isFixedSize || !m_image)
    calcGeometry();
  propagateSize();
  update();
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                   Mouse                                   */
/*                                                                           */
/* ------------------------------------------------------------------------- */

/*!
    Three different operations can be performed using the mouse, and the
    routines in this section serve all of them:

    1) The press/release events are exposed to the application
    2) Marking (press and move left button) and Pasting (press middle button)
    3) The right mouse button is used from the configuration menu

    NOTE: During the marking process we attempt to keep the cursor within
    the bounds of the text as being displayed by setting the mouse position
    whenever the mouse has left the text area.

    Two reasons to do so:
    1) QT does not allow the `grabMouse' to confine-to the TerminalDisplay.
       Thus a `XGrapPointer' would have to be used instead.
    2) Even if so, this would not help too much, since the text area
       of the TerminalDisplay is normally not identical with it's bounds.

    The disadvantage of the current handling is, that the mouse can visibly
    leave the bounds of the widget and is then moved back. Because of the
    current construction, and the reasons mentioned above, we cannot do better
    without changing the overall construction.
*/

/*!
*/

void TerminalDisplay::mousePressEvent(TQMouseEvent* ev)
{
//printf("press [%d,%d] %d\n",ev->x()/m_fontWidth,ev->y()/m_fontHeight,ev->button());

  if ( m_possibleTripleClick && (ev->button()==TQt::LeftButton) ) {
    mouseTripleClickEvent(ev);
    return;
  }

  if ( !contentsRect().contains(ev->pos()) ) return;
  TQPoint tL  = contentsRect().topLeft();
  int    tLx = tL.x();
  int    tLy = tL.y();

  TQPoint pos = TQPoint((ev->x()-tLx-m_contentLeft+(m_fontWidth/2))/m_fontWidth,(ev->y()-tLy-m_contentTop)/m_fontHeight);

//printf("press top left [%d,%d] by=%d\n",tLx,tLy, m_contentTop);
  if ( ev->button() == TQt::LeftButton)
  {
    m_lineSelectionMode = false;
    m_wordSelectionMode = false;

    emit isBusySelecting(true); // Keep it steady...
    // Drag only when the Control key is hold
    bool selected = false;
    // The receiver of the checkIsSelected() signal will adjust
    // 'selected' accordingly.
    emit checkIsSelected(pos.x(), pos.y(), selected);
    if ((!m_ctrlRequiredForDrag || ev->state() & ControlButton) && selected ) {
      // The user clicked inside selected text
      m_dragInfo.state = diPending;
      m_dragInfo.start = ev->pos();
    }
    else {
      // No reason to ever start a drag event
      m_dragInfo.state = diNone;

      m_preserveLineBreaks = !( ( ev->state() & ControlButton ) && !(ev->state() & AltButton) );
      m_columnSelectionMode = (ev->state() & AltButton) && (ev->state() & ControlButton);

      if (m_usesMouseTracking || (ev->state() & ShiftButton))
      {
        emit clearSelectionSignal();
        pos.ry() += m_scrollBar->value();
        m_iPntSel = m_pntSel = pos;
        m_actSel = 1; // left mouse button pressed but nothing selected yet.
        grabMouse(   /*crossCursor*/  ); // handle with care!
      }
      else
      {
        emit mouseSignal( mouseButton(0, ev->state()), (ev->x()-tLx-m_contentLeft)/m_fontWidth +1, (ev->y()-tLy-m_contentTop)/m_fontHeight +1 +m_scrollBar->value() -m_scrollBar->maxValue(), 0 );
      }
    }
  }
  else if ( ev->button() == TQt::MidButton )
  {
    if ( m_usesMouseTracking || (!m_usesMouseTracking && (ev->state() & ShiftButton)) )
      emitSelection(true,ev->state() & ControlButton);
    else
      emit mouseSignal( mouseButton(1, ev->state()), (ev->x()-tLx-m_contentLeft)/m_fontWidth +1, (ev->y()-tLy-m_contentTop)/m_fontHeight +1 +m_scrollBar->value() -m_scrollBar->maxValue(), 0 );
  }
  else if ( ev->button() == TQt::RightButton )
  {
    if (m_usesMouseTracking || (ev->state() & ShiftButton)) {
      m_configureRequestPoint = TQPoint( ev->x(), ev->y() );
      emit configureRequest( this, ev->state()&(ShiftButton|ControlButton), ev->x(), ev->y() );
    }
    else
      emit mouseSignal( mouseButton(2, ev->state()), (ev->x()-tLx-m_contentLeft)/m_fontWidth +1, (ev->y()-tLy-m_contentTop)/m_fontHeight +1 +m_scrollBar->value() -m_scrollBar->maxValue(), 0 );
  }
}

void TerminalDisplay::mouseMoveEvent(TQMouseEvent* ev)
{
  // for auto-hiding the cursor, we need mouseTracking
  if (ev->state() == TQt::NoButton ) return;

  if (m_dragInfo.state == diPending) {
    // we had a mouse down, but haven't confirmed a drag yet
    // if the mouse has moved sufficiently, we will confirm

   int distance = TDEGlobalSettings::dndEventDelay();
   if ( ev->x() > m_dragInfo.start.x() + distance || ev->x() < m_dragInfo.start.x() - distance ||
        ev->y() > m_dragInfo.start.y() + distance || ev->y() < m_dragInfo.start.y() - distance) {
      // we've left the drag square, we can start a real drag operation now
      emit isBusySelecting(false); // Ok.. we can breath again.
      emit clearSelectionSignal();
      doDrag();
    }
    return;
  } else if (m_dragInfo.state == diDragging) {
    // this isn't technically needed because mouseMoveEvent is suppressed during
    // Qt drag operations, replaced by dragMoveEvent
    return;
  }

  if (m_actSel == 0) return;

 // don't extend selection while pasting
  if (ev->state() & TQt::MidButton) return;

  extendSelection( ev->pos() );
}

void TerminalDisplay::setSelectionEnd()
{
  extendSelection( m_configureRequestPoint );
}

void TerminalDisplay::extendSelection( TQPoint pos )
{
  //if ( !contentsRect().contains(ev->pos()) ) return;
  TQPoint tL  = contentsRect().topLeft();
  int    tLx = tL.x();
  int    tLy = tL.y();
  int    scroll = m_scrollBar->value();

  // we're in the process of moving the mouse with the left button pressed
  // the mouse cursor will kept caught within the bounds of the text in
  // this widget.

  // Adjust position within text area bounds. See FIXME above.
  TQPoint oldpos = pos;
  if ( pos.x() < tLx+m_contentLeft )                  pos.setX( tLx+m_contentLeft );
  if ( pos.x() > tLx+m_contentLeft+m_columns*m_fontWidth-1 ) pos.setX( tLx+m_contentLeft+m_columns*m_fontWidth );
  if ( pos.y() < tLy+m_contentTop )                   pos.setY( tLy+m_contentTop );
  if ( pos.y() > tLy+m_contentTop+m_lines*m_fontHeight-1 )    pos.setY( tLy+m_contentTop+m_lines*m_fontHeight-1 );

  // check if we produce a mouse move event by this
  if ( pos != oldpos ) cursor().setPos(mapToGlobal(pos));

  if ( pos.y() == tLy+m_contentTop+m_lines*m_fontHeight-1 )
  {
    m_scrollBar->setValue(m_scrollBar->value()+yMouseScroll); // scrollforward
  }
  if ( pos.y() == tLy+m_contentTop )
  {
    m_scrollBar->setValue(m_scrollBar->value()-yMouseScroll); // scrollback
  }

  TQPoint here = TQPoint((pos.x()-tLx-m_contentLeft+(m_fontWidth/2))/m_fontWidth,(pos.y()-tLy-m_contentTop)/m_fontHeight);
  TQPoint ohere;
  TQPoint iPntSelCorr = m_iPntSel;
  iPntSelCorr.ry() -= m_scrollBar->value();
  TQPoint pntSelCorr = m_pntSel;
  pntSelCorr.ry() -= m_scrollBar->value();
  bool swapping = false;

  if ( m_wordSelectionMode )
  {
    // Extend to word boundaries
    int i;
    int selClass;

    bool left_not_right = ( here.y() < iPntSelCorr.y() ||
	   (here.y() == iPntSelCorr.y() && here.x() < iPntSelCorr.x()) );
    bool old_left_not_right = ( pntSelCorr.y() < iPntSelCorr.y() ||
	   (pntSelCorr.y() == iPntSelCorr.y() && pntSelCorr.x() < iPntSelCorr.x()) );
    swapping = left_not_right != old_left_not_right;

    // Find left (left_not_right ? from here : from start)
    TQPoint left = left_not_right ? here : iPntSelCorr;
    i = loc(left.x(),left.y());
    if (i>=0 && i<=m_imageSize) {
      selClass = charClass(m_image[i].m_character);
      while ( ((left.x()>0) || (left.y()>0 && m_line_wrapped[left.y()-1])) && charClass(m_image[i-1].m_character) == selClass )
      { i--; if (left.x()>0) left.rx()--; else {left.rx()=m_columns-1; left.ry()--;} }
    }

    // Find left (left_not_right ? from start : from here)
    TQPoint right = left_not_right ? iPntSelCorr : here;
    i = loc(right.x(),right.y());
    if (i>=0 && i<=m_imageSize) {
      selClass = charClass(m_image[i].m_character);
      while( ((right.x()<m_columns-1) || (right.y()<m_lines-1 && m_line_wrapped[right.y()])) && charClass(m_image[i+1].m_character) == selClass )
      { i++; if (right.x()<m_columns-1) right.rx()++; else {right.rx()=0; right.ry()++; } }
    }

    // Pick which is start (ohere) and which is extension (here)
    if ( left_not_right )
    {
      here = left; ohere = right;
    }
    else
    {
      here = right; ohere = left;
    }
    ohere.rx()++;
  }

  if ( m_lineSelectionMode )
  {
    // Extend to complete line
    bool above_not_below = ( here.y() < iPntSelCorr.y() );

    TQPoint above = above_not_below ? here : iPntSelCorr;
    TQPoint below = above_not_below ? iPntSelCorr : here;

    while (above.y()>0 && m_line_wrapped[above.y()-1])
      above.ry()--;
    while (below.y()<m_lines-1 && m_line_wrapped[below.y()])
      below.ry()++;

    above.setX(0);
    below.setX(m_columns-1);

    // Pick which is start (ohere) and which is extension (here)
    if ( above_not_below )
    {
      here = above; ohere = below;
    }
    else
    {
      here = below; ohere = above;
    }

    TQPoint newSelBegin = TQPoint( ohere.x(), ohere.y() );
    swapping = !(m_tripleSelBegin==newSelBegin);
    m_tripleSelBegin = newSelBegin;

    ohere.rx()++;
  }

  int offset = 0;
  if ( !m_wordSelectionMode && !m_lineSelectionMode )
  {
    int i;
    int selClass;

    bool left_not_right = ( here.y() < iPntSelCorr.y() ||
	    (here.y() == iPntSelCorr.y() && here.x() < iPntSelCorr.x()) );
    bool old_left_not_right = ( pntSelCorr.y() < iPntSelCorr.y() ||
      (pntSelCorr.y() == iPntSelCorr.y() && pntSelCorr.x() < iPntSelCorr.x()) );
    swapping = left_not_right != old_left_not_right;

    // Find left (left_not_right ? from here : from start)
    TQPoint left = left_not_right ? here : iPntSelCorr;

    // Find left (left_not_right ? from start : from here)
    TQPoint right = left_not_right ? iPntSelCorr : here;
    if ( right.x() > 0 && !m_columnSelectionMode )
    {
      i = loc(right.x(),right.y());
      if (i>=0 && i<=m_imageSize) {
        selClass = charClass(m_image[i-1].m_character);
        if (selClass == ' ')
        {
          while ( right.x() < m_columns-1 && charClass(m_image[i+1].m_character) == selClass && (right.y()<m_lines-1) && !m_line_wrapped[right.y()])
          { i++; right.rx()++; }
          if (right.x() < m_columns-1)
            right = left_not_right ? iPntSelCorr : here;
          else
            right.rx()++;  // will be balanced later because of offset=-1;
        }
      }
    }

    // Pick which is start (ohere) and which is extension (here)
    if ( left_not_right )
    {
      here = left; ohere = right; offset = 0;
    }
    else
    {
      here = right; ohere = left; offset = -1;
    }
  }

  if ((here == pntSelCorr) && (scroll == m_scrollBar->value())) return; // not moved

  if (here == ohere) return; // It's not left, it's not right.

  if ( m_actSel < 2 || swapping )
  {
    if ( m_columnSelectionMode && !m_lineSelectionMode && !m_wordSelectionMode )
      emit beginSelectionSignal( ohere.x(), ohere.y(), true );
    else
      emit beginSelectionSignal( ohere.x()-1-offset, ohere.y(), false );
  }

  m_actSel = 2; // within selection
  m_pntSel = here;
  m_pntSel.ry() += m_scrollBar->value();

  if ( m_columnSelectionMode && !m_lineSelectionMode && !m_wordSelectionMode )
    emit extendSelectionSignal( here.x(), here.y() );
  else
    emit extendSelectionSignal( here.x()+offset, here.y() );
}

void TerminalDisplay::mouseReleaseEvent(TQMouseEvent* ev)
{
//printf("release [%d,%d] %d\n",ev->x()/m_fontWidth,ev->y()/m_fontHeight,ev->button());
  if ( ev->button() == TQt::LeftButton)
  {
    emit isBusySelecting(false); // Ok.. we can breath again.
    if(m_dragInfo.state == diPending)
    {
      // We had a drag event pending but never confirmed.  Kill selection
      emit clearSelectionSignal();
    }
    else
    {
      if ( m_actSel > 1 )
          emit endSelectionSignal(m_preserveLineBreaks);
      m_actSel = 0;

      //FIXME: emits a release event even if the mouse is
      //       outside the range. The procedure used in `mouseMoveEvent'
      //       applies here, too.

      TQPoint tL  = contentsRect().topLeft();
      int    tLx = tL.x();
      int    tLy = tL.y();

      if (!m_usesMouseTracking && !(ev->state() & ShiftButton))
        emit mouseSignal( mouseButton(0, ev->state()), // left button release
                        (ev->x()-tLx-m_contentLeft)/m_fontWidth + 1,
                        (ev->y()-tLy-m_contentTop)/m_fontHeight + 1 +m_scrollBar->value() -m_scrollBar->maxValue(), 2);
      releaseMouse();
    }
    m_dragInfo.state = diNone;
  }
  if ( !m_usesMouseTracking && ((ev->button() == TQt::RightButton && !(ev->state() & ShiftButton))
                        || ev->button() == TQt::MidButton) ) {
    TQPoint tL  = contentsRect().topLeft();
    int    tLx = tL.x();
    int    tLy = tL.y();

    emit mouseSignal( mouseButton(ev->button() == TQt::MidButton ? 1 : 2, ev->state()),
                      (ev->x()-tLx-m_contentLeft)/m_fontWidth +1,
                      (ev->y()-tLy-m_contentTop)/m_fontHeight +1 +m_scrollBar->value() -m_scrollBar->maxValue(), 2 );
    releaseMouse();
  }
}

void TerminalDisplay::mouseDoubleClickEvent(TQMouseEvent* ev)
{
  if ( ev->button() != TQt::LeftButton) return;

  TQPoint tL  = contentsRect().topLeft();
  int    tLx = tL.x();
  int    tLy = tL.y();
  TQPoint pos = TQPoint((ev->x()-tLx-m_contentLeft)/m_fontWidth,(ev->y()-tLy-m_contentTop)/m_fontHeight);

  // pass on double click as two clicks.
  if (!m_usesMouseTracking && !(ev->state() & ShiftButton))
  {
    // Send just _ONE_ click event, since the first click of the double click
    // was already sent by the click handler!
    emit mouseSignal( mouseButton(0, ev->state()), pos.x()+1, pos.y()+1 +m_scrollBar->value() -m_scrollBar->maxValue(), 0 ); // left button
    return;
  }


  emit clearSelectionSignal();
  TQPoint bgnSel = pos;
  TQPoint endSel = pos;
  int i = loc(bgnSel.x(),bgnSel.y());
  m_iPntSel = bgnSel;
  m_iPntSel.ry() += m_scrollBar->value();

  m_wordSelectionMode = true;

  // find word boundaries...
  int selClass = charClass(m_image[i].m_character);
  {
    // set the start...
     int x = bgnSel.x();
     while ( ((x>0) || (bgnSel.y()>0 && m_line_wrapped[bgnSel.y()-1])) && charClass(m_image[i-1].m_character) == selClass )
     { i--; if (x>0) x--; else {x=m_columns-1; bgnSel.ry()--;} }
     bgnSel.setX(x);
     emit beginSelectionSignal( bgnSel.x(), bgnSel.y(), false );

     // set the end...
     i = loc( endSel.x(), endSel.y() );
     x = endSel.x();
     while( ((x<m_columns-1) || (endSel.y()<m_lines-1 && m_line_wrapped[endSel.y()])) && charClass(m_image[i+1].m_character) == selClass )
     { i++; if (x<m_columns-1) x++; else {x=0; endSel.ry()++; } }
     endSel.setX(x);

     // In word selection mode don't select @ (64) if at end of word.
     if ( ( TQChar( m_image[i].m_character ) == '@' ) && ( ( endSel.x() - bgnSel.x() ) > 0 ) )
       endSel.setX( x - 1 );

     m_actSel = 2; // within selection
     emit extendSelectionSignal( endSel.x(), endSel.y() );
     emit endSelectionSignal(m_preserveLineBreaks);
   }

  m_possibleTripleClick=true;
  TQTimer::singleShot(TQApplication::doubleClickInterval(),this,TQ_SLOT(tripleClickTimeout()));
}

void TerminalDisplay::wheelEvent( TQWheelEvent* ev )
{
  if (ev->orientation() != TQt::Vertical)
    return;

  if (ev->state() & ControlButton) {
      if (ev->delta() > 0) {
          increaseFontSize();
      }
      else {
          decreaseFontSize();
      }
      ev->accept();
      return;
  }

  if ( m_usesMouseTracking )
  {
		if (!m_screen || m_screen->hasScroll() || (m_scrollBar->maxValue() == 0 && m_screenIndex == 0))
		{
		  // Send event to scroll bar
    	TQApplication::sendEvent(m_scrollBar, ev);
    }
		else
		{
		  // Terminal window can not be scrolled, so emulate key up/key down when mouse wheel is used
		  TQKeyEvent ke(TQEvent::KeyPress, ev->delta() > 0 ? TQt::Key_Up : TQt::Key_Down, 0, TQt::NoButton);
      for (int i = 0;  i < TQApplication::wheelScrollLines();  ++i)
      {
  	    emit keyPressedSignal(&ke);
  	  }
		}
	}
  else
  {
    TQPoint tL  = contentsRect().topLeft();
    int    tLx = tL.x();
    int    tLy = tL.y();
    TQPoint pos = TQPoint((ev->x()-tLx-m_contentLeft)/m_fontWidth,(ev->y()-tLy-m_contentTop)/m_fontHeight);
    emit mouseSignal( mouseButton(ev->delta() > 0 ? 4 : 5, ev->state()), pos.x() + 1, pos.y() + 1 +m_scrollBar->value() -m_scrollBar->maxValue(), 0 );
  }
}

void TerminalDisplay::tripleClickTimeout()
{
  m_possibleTripleClick=false;
}

void TerminalDisplay::mouseTripleClickEvent(TQMouseEvent* ev)
{
  TQPoint tL  = contentsRect().topLeft();
  int    tLx = tL.x();
  int    tLy = tL.y();
  m_iPntSel = TQPoint((ev->x()-tLx-m_contentLeft)/m_fontWidth,(ev->y()-tLy-m_contentTop)/m_fontHeight);

  emit clearSelectionSignal();

  m_lineSelectionMode = true;
  m_wordSelectionMode = false;

  m_actSel = 2; // within selection
  emit isBusySelecting(true); // Keep it steady...

  while (m_iPntSel.y()>0 && m_line_wrapped[m_iPntSel.y()-1])
    m_iPntSel.ry()--;
  if (m_cutToBeginningOfLine) {
    // find word boundary start
    int i = loc(m_iPntSel.x(),m_iPntSel.y());
    int selClass = charClass(m_image[i].m_character);
    int x = m_iPntSel.x();
    while ( ((x>0) || (m_iPntSel.y()>0 && m_line_wrapped[m_iPntSel.y()-1])) && charClass(m_image[i-1].m_character) == selClass )
    { i--; if (x>0) x--; else {x=m_columns-1; m_iPntSel.ry()--;} }

    emit beginSelectionSignal( x, m_iPntSel.y(), false );
    m_tripleSelBegin = TQPoint( x, m_iPntSel.y() );
  }
  else {
    emit beginSelectionSignal( 0, m_iPntSel.y(), false );
    m_tripleSelBegin = TQPoint( 0, m_iPntSel.y() );
  }

  while (m_iPntSel.y()<m_lines-1 && m_line_wrapped[m_iPntSel.y()])
    m_iPntSel.ry()++;
  emit extendSelectionSignal( m_columns-1, m_iPntSel.y() );

  emit endSelectionSignal(m_preserveLineBreaks);

  m_iPntSel.ry() += m_scrollBar->value();
}

void TerminalDisplay::focusInEvent( TQFocusEvent * )
{
  repaint(m_cursorRect, true);  // *do* erase area, to get rid of the
                              // hollow cursor rectangle.
}


void TerminalDisplay::focusOutEvent( TQFocusEvent * )
{
  repaint(m_cursorRect, true);  // don't erase area
}

bool TerminalDisplay::focusNextPrevChild( bool next )
{
  if (next)
    return false; // This disables changing the active part in konqueror
                  // when pressing Tab
  return TQFrame::focusNextPrevChild( next );
}


int TerminalDisplay::charClass(uint16_t ch) const
{
    TQChar qch=TQChar(ch);
    if ( qch.isSpace() ) return ' ';

    if ( qch.isLetterOrNumber() || m_wordCharacters.contains(qch, false) )
    return 'a';

    // Everything else is weird
    return 1;
}

void TerminalDisplay::setWordCharacters(TQString wc)
{
	m_wordCharacters = wc;
}

void TerminalDisplay::setUsesMouseTracking(bool on)
{
  m_usesMouseTracking = on;
  setCursor( m_usesMouseTracking ? TQt::ibeamCursor : TQt::arrowCursor );
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                               Clipboard                                   */
/*                                                                           */
/* ------------------------------------------------------------------------- */

#undef KeyPress

void TerminalDisplay::emitText(TQString text)
{
  if (!text.isEmpty()) {
    TQKeyEvent e(TQEvent::KeyPress, 0,-1,0, text);
    emit keyPressedSignal(&e); // expose as a big fat keypress event
  }
}

void TerminalDisplay::emitSelection(bool useXselection,bool appendReturn)
// Paste Clipboard by simulating keypress events
{
  TQApplication::clipboard()->setSelectionMode( useXselection );
  TQString text = TQApplication::clipboard()->text();
  if ( ! text.isEmpty() )
  {
    text.replace("\n", "\r");
    if (m_bracketedPasteMode)
    {
      text.prepend("\033[200~");
      text.append("\033[201~");
    }
    if(appendReturn)
      text.append("\r");
    TQKeyEvent e(TQEvent::KeyPress, 0,-1,0, text);
    emit keyPressedSignal(&e); // expose as a big fat keypress event
    emit clearSelectionSignal();
  }
  TQApplication::clipboard()->setSelectionMode( false );
}

void TerminalDisplay::setSelection(const TQString& t)
{
  // Disconnect signal while WE set the clipboard
  TQClipboard *cb = TQApplication::clipboard();
  TQObject::disconnect( cb, TQ_SIGNAL(selectionChanged()),
                     this, TQ_SLOT(onClearSelection()) );

  cb->setSelectionMode( true );
  cb->setText(t);
  cb->setSelectionMode( false );

  TQObject::connect( cb, TQ_SIGNAL(selectionChanged()),
                     this, TQ_SLOT(onClearSelection()) );
}

void TerminalDisplay::copyToClipboard()
{
  emit copySelectionSignal();
}

void TerminalDisplay::pasteFromClipboard()
{
  emitSelection(false,false);
}

void TerminalDisplay::pasteFromX11Selection()
{
  emitSelection(true,false);
}

void TerminalDisplay::onClearSelection()
{
  emit clearSelectionSignal();
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                Keyboard                                   */
/*                                                                           */
/* ------------------------------------------------------------------------- */

//FIXME: an `eventFilter' has been installed instead of a `keyPressEvent'
//       due to a bug in `QT' or the ignorance of the author to prevent
//       repaint events being emitted to the screen whenever one leaves
//       or reenters the screen to/from another application.
//
//   Troll says one needs to change focusInEvent() and focusOutEvent(),
//   which would also let you have an in-focus cursor and an out-focus
//   cursor like xterm does.

// for the auto-hide cursor feature, I added empty focusInEvent() and
// focusOutEvent() so that update() isn't called.
// For auto-hide, we need to get keypress-events, but we only get them when
// we have focus.

void TerminalDisplay::doScroll(int lines)
{
  m_scrollBar->setValue(m_scrollBar->value()+lines);
}

bool TerminalDisplay::eventFilter( TQObject *obj, TQEvent *e )
{
  if ( (e->type() == TQEvent::Accel ||
       e->type() == TQEvent::AccelAvailable ) && tqApp->focusWidget() == this )
  {
      static_cast<TQKeyEvent*>( e )->ignore();
      return false;
  }
  if ( obj != this /* when embedded */ && obj != parent() /* when standalone */ )
      return false; // not us
  if ( e->type() == TQEvent::KeyPress )
  {
    TQKeyEvent *ke = static_cast<TQKeyEvent*>(e);

    m_actSel=0; // Key stroke implies a m_screen update, so TerminalDisplay won't
              // know where the current selection is.

    if (m_allowBlinkingCursor) {
      m_blinkCursorTimer->start(1000);
      if (m_cursorBlinking)
        blinkCursorEvent();
      else
        m_cursorBlinking = false;
    }

    emit keyPressedSignal(ke);
    return true;
  }
  if ( e->type() == TQEvent::Enter )
  {
    TQObject::disconnect( (TQObject*)m_clipboard, TQ_SIGNAL(dataChanged()),
      this, TQ_SLOT(onClearSelection()) );
  }
  if ( e->type() == TQEvent::Leave )
  {
    TQObject::connect( (TQObject*)m_clipboard, TQ_SIGNAL(dataChanged()),
      this, TQ_SLOT(onClearSelection()) );
  }
  return TQFrame::eventFilter( obj, e );
}

void TerminalDisplay::imStartEvent( TQIMEvent */*e*/ )
{
  m_imStart = m_cursorCol;
  m_imStartLine = m_cursorLine;
  m_imPreeditLength = 0;

  m_imEnd = m_imSelStart = m_imSelEnd = 0;
  m_isIMEdit = m_isIMSel = false;
}

void TerminalDisplay::imComposeEvent( TQIMEvent *e )
{
  TQString text = TQString::null;
  if ( m_imPreeditLength > 0 ) {
    text.fill( '\010', m_imPreeditLength );
  }

  m_imEnd = m_imStart + string_width( e->text() );

  TQString tmpStr = e->text().left( e->cursorPos() );
  m_imSelStart = m_imStart + string_width( tmpStr );

  tmpStr = e->text().mid( e->cursorPos(), e->selectionLength() );
  m_imSelEnd = m_imSelStart + string_width( tmpStr );
  m_imPreeditLength = e->text().length();
  m_imPreeditText = e->text();
  text += e->text();

  if ( text.length() > 0 ) {
    TQKeyEvent ke( TQEvent::KeyPress, 0, -1, 0, text );
    emit keyPressedSignal( &ke );
  }
}

void TerminalDisplay::imEndEvent( TQIMEvent *e )
{
  TQString text = TQString::null;
  if ( m_imPreeditLength > 0 ) {
      text.fill( '\010', m_imPreeditLength );
  }

  m_imEnd = m_imSelStart = m_imSelEnd = 0;
  text += e->text();
  if ( text.length() > 0 ) {
    TQKeyEvent ke( TQEvent::KeyPress, 0, -1, 0, text );
    emit keyPressedSignal( &ke );
  }

  TQPoint tL  = contentsRect().topLeft();
  int tLx = tL.x();
  int tLy = tL.y();

  TQRect repaintRect = TQRect( m_contentLeft+tLx, m_contentTop+tLy+m_fontHeight*m_imStartLine,
                             contentsRect().width(), contentsRect().height() );
  m_imStart = 0;
  m_imPreeditLength = 0;

  m_isIMEdit = m_isIMSel = false;
  repaint( repaintRect, true );
}

// Override any Ctrl+<key> accelerator when pressed with the keyboard
// focus in TerminalDisplay, so that the key will be passed to the terminal instead.
bool TerminalDisplay::event( TQEvent *e )
{
  if ( e->type() == TQEvent::AccelOverride )
  {
    TQKeyEvent *ke = static_cast<TQKeyEvent*>( e );
    KKey key( ke );
    int keyCodeQt = key.keyCodeQt();

    if ( !standalone() && (ke->state() == ControlButton) )
    {
      ke->accept();
      return true;
    }

    // Override any of the following accelerators:
    switch ( keyCodeQt )
    {
      case Key_Tab:
      case Key_Delete:
        ke->accept();
        return true;
    }
  }
  return TQFrame::event( e );
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                  Frame                                    */
/*                                                                           */
/* ------------------------------------------------------------------------- */

void TerminalDisplay::frameChanged()
{
  propagateSize();
  update();
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                   Sound                                   */
/*                                                                           */
/* ------------------------------------------------------------------------- */

void TerminalDisplay::setBellMode(int mode)
{
  m_bellMode=mode;
}

void TerminalDisplay::bell(bool visibleSession, TQString message)
{
  if (m_bellTimer.isActive())
          return;

  //minimum delay in milliseconds between each bell event
  //for the 3 different types of bells.
  const int BELLSYSTEM_DELAY = 100;
  const int BELLNOTIFY_DELAY = 500; //longer to avoid horrible noise with several audible system
                                    //notifications in close succession
  const int BELLVISUAL_DELAY = 500; //longer to avoid ugly flickering with several flashes in close
                                    //succession

  if (m_bellMode==BELLNONE) return;

  if (m_bellMode==BELLSYSTEM) {
    m_bellTimer.start(BELLSYSTEM_DELAY,true);
    KNotifyClient::beep();
  } else if (m_bellMode==BELLNOTIFY) {
    m_bellTimer.start(BELLNOTIFY_DELAY,true);

    if (visibleSession)
      KNotifyClient::event(winId(), "BellVisible", message);
    else
      KNotifyClient::event(winId(), "BellInvisible", message);
  } else if (m_bellMode==BELLVISUAL) {
    m_bellTimer.start(BELLVISUAL_DELAY,true);
    
    swapFGBGColors();
    TQTimer::singleShot(200,this,TQ_SLOT(swapFGBGColors()));
  }
}

void TerminalDisplay::swapFGBGColors()
{
  ColorEntry color = m_colorTable[1];
  m_colorTable[1]=m_colorTable[0];
  m_colorTable[0]= color;
  m_colorsSwapped = !m_colorsSwapped;
  update();
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                 Auxiluary                                 */
/*                                                                           */
/* ------------------------------------------------------------------------- */

void TerminalDisplay::clearImage()
// initialize the image
// for internal use only
{
  // We initialize m_image[m_imageSize] too. See makeImage()
  for (int i = 0; i <= m_imageSize; i++)
  {
    m_image[i].m_character = ' ';
    m_image[i].m_fgColor = CharacterColor(COLOR_SPACE_DEFAULT,DEFAULT_FORE_COLOR);
    m_image[i].m_bgColor = CharacterColor(COLOR_SPACE_DEFAULT,DEFAULT_BACK_COLOR);
    m_image[i].m_ulColor = CharacterColor();
    m_image[i].m_rendition = DEFAULT_RENDITION;
  }
}

// Create Image ///////////////////////////////////////////////////////

void TerminalDisplay::calcGeometry()
{
  m_scrollBar->resize(TQApplication::style().pixelMetric(TQStyle::PM_ScrollBarExtent),
                    contentsRect().height());
  switch(m_scrollBarPosition)
  {
    case SCRNONE :
     m_contentLeft = m_rimX;
     m_contentWidth = contentsRect().width() - 2 * m_rimX;
     m_scrollBar->hide();
     break;
    case SCRLEFT :
     m_contentLeft = m_rimX+m_scrollBar->width();
     m_contentWidth = contentsRect().width() - 2 * m_rimX - m_scrollBar->width();
     m_scrollBar->move(contentsRect().topLeft());
     m_scrollBar->show();
     break;
    case SCRRIGHT:
     m_contentLeft = m_rimX;
     m_contentWidth = contentsRect().width()  - 2 * m_rimX - m_scrollBar->width();
     m_scrollBar->move(contentsRect().topRight() - TQPoint(m_scrollBar->width()-1,0));
     m_scrollBar->show();
     break;
  }

  //FIXME: support 'rounding' styles
  m_contentTop = m_rimY;
  m_contentHeight = contentsRect().height() - 2 * m_rimY + /* mysterious */ 1;

  if (!m_isFixedSize)
  {
     m_columns = m_contentWidth / m_fontWidth;

     if (m_columns<1) {
       kdDebug(1211) << "TerminalDisplay::calcGeometry: m_columns=" << m_columns << endl;
       m_columns=1;
     }
     m_lines = m_contentHeight / m_fontHeight;
  }
}

void TerminalDisplay::makeImage()
{
  calcGeometry();
  m_imageSize=m_lines*m_columns;
  // We over-commit 1 character so that we can be more relaxed in dealing with
  // certain boundary conditions: m_image[m_imageSize] is a valid but unused position
  m_image = (Character*) malloc((m_imageSize+1)*sizeof(Character));
  clearImage();
}

// calculate the needed size
void TerminalDisplay::setSize(int cols, int lins)
{
  int frw = width() - contentsRect().width();
  int frh = height() - contentsRect().height();
  int scw = (m_scrollBarPosition==SCRNONE?0:m_scrollBar->width());
  m_size = TQSize(m_fontWidth*cols + 2*m_rimX + frw + scw, m_fontHeight*lins + 2*m_rimY + frh + /* mysterious */ 1);
  updateGeometry();
}

void TerminalDisplay::setFixedSize(int cols, int lins)
{
  m_isFixedSize = true;
  m_columns = cols;
  m_lines = lins;
  if (m_image)
  {
     free(m_image);
     makeImage();
  }
  setSize(cols, lins);
  TQFrame::setFixedSize(m_size);
}

TQSize TerminalDisplay::sizeHint() const
{
  return m_size;
}

void TerminalDisplay::styleChange(TQStyle &)
{
    propagateSize();
}


/* --------------------------------------------------------------------- */
/*                                                                       */
/* Drag & Drop                                                           */
/*                                                                       */
/* --------------------------------------------------------------------- */

void TerminalDisplay::dragEnterEvent(TQDragEnterEvent* e)
{
  e->accept(TQTextDrag::canDecode(e) ||
      KURLDrag::canDecode(e));
}

enum dropPopupOptions { paste, cd, cp, ln, mv };

void TerminalDisplay::dropEvent(TQDropEvent* event)
{
   if (!m_drop)
   {
      m_drop = new TDEPopupMenu(this);
      m_drop->insertItem( i18n("Paste"), paste );
      m_drop->insertSeparator();
      m_drop->insertItem( "cd", cd );
      m_drop->insertItem( "cp", cp );
      m_drop->insertItem( "ln", ln );
      m_drop->insertItem( "mv", mv );
      connect(m_drop, TQ_SIGNAL(activated(int)), TQ_SLOT(dropMenuActivated(int)));
   };
    // The current behaviour when url(s) are dropped is
    // * if there is only ONE url and if it's a LOCAL one, ask for paste or cd/cp/ln/mv
    // * if there are only LOCAL urls, ask for paste or cp/ln/mv
    // * in all other cases, just paste
    //   (for non-local ones, or for a list of URLs, 'cd' is nonsense)
  KURL::List urllist;
  m_dndFileCount = 0;
  m_dropText = "";
  bool justPaste = true;

  if(KURLDrag::decode(event, urllist)) {
    justPaste =false;
    if (!urllist.isEmpty()) {
      KURL::List::Iterator it;

      m_drop->setItemEnabled( cd, true );
      m_drop->setItemEnabled( ln, true );

      for ( it = urllist.begin(); it != urllist.end(); ++it ) {
        if(m_dndFileCount++ > 0) {
          m_dropText += " ";
	  m_drop->setItemEnabled(cd,false);
        }
        KURL url = TDEIO::NetAccess::mostLocalURL( *it, nullptr );
        TQString tmp;
        if (url.isLocalFile()) {
          tmp = url.path(); // local URL : remove protocol. This helps "ln" & "cd" and doesn't harm the others
        } else if ( url.protocol() == TQString::fromLatin1( "mailto" ) ) {
	  justPaste = true;
	  break;
	} else {
          tmp = url.url();
	  m_drop->setItemEnabled( cd, false );
	  m_drop->setItemEnabled( ln, false );
        }
        if (urllist.count()>1)
          KRun::shellQuote(tmp);
        m_dropText += tmp;
      }

      if (!justPaste) m_drop->popup(mapToGlobal(event->pos()));
    }
  }
  if(justPaste && TQTextDrag::decode(event, m_dropText)) {
    kdDebug(1211) << "Drop:" << m_dropText.local8Bit() << "\n";
    emit sendStringToEmu(m_dropText.local8Bit());
    // Paste it
  }
}

void TerminalDisplay::doDrag()
{
  m_dragInfo.state = diDragging;
  m_dragInfo.dragObject = new TQTextDrag(TQApplication::clipboard()->text(TQClipboard::Selection), this);
  m_dragInfo.dragObject->dragCopy();
  // Don't delete the TQTextDrag object.  Qt will delete it when it's done with it.
}

void TerminalDisplay::dropMenuActivated(int item)
{
   switch (item)
  {
   case paste:
      if (m_dndFileCount==1)
        KRun::shellQuote(m_dropText);
      emit sendStringToEmu(m_dropText.local8Bit());
      setActiveWindow();
      break;
   case cd:
     emit sendStringToEmu("cd ");
      struct stat statbuf;
      if ( ::stat( TQFile::encodeName( m_dropText ), &statbuf ) == 0 )
      {
         if ( !S_ISDIR(statbuf.st_mode) )
         {
            KURL url;
            url.setPath( m_dropText );
            m_dropText = url.directory( true, false ); // remove filename
         }
      }
      KRun::shellQuote(m_dropText);
      emit sendStringToEmu(m_dropText.local8Bit());
      emit sendStringToEmu("\n");
      setActiveWindow();
      break;
   case cp:
     emit sendStringToEmu("kfmclient copy " );
     break;
   case ln:
     emit sendStringToEmu("ln -s ");
     break;
   case mv:
     emit sendStringToEmu("kfmclient move " );
     break;
   }
   if (item>cd && item<=mv) {
      if (m_dndFileCount==1)
        KRun::shellQuote(m_dropText);
      emit sendStringToEmu(m_dropText.local8Bit());
      emit sendStringToEmu(" .\n");
      setActiveWindow();
   }
}

uint TerminalDisplay::lineSpacing() const
{
  return m_lineSpacing;
}

void TerminalDisplay::setLineSpacing(uint i)
{
  m_lineSpacing = i;
  setVTFont(font()); // Trigger an update.
}

}

#include "TerminalDisplay.moc"
