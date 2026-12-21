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

#ifndef TERMINAL_DISPLAY_H
#define TERMINAL_DISPLAY_H

#include <tqbitarray.h>
#include <tqwidget.h>
#include <tqcolor.h>
#include <tqkeycode.h>
#include <tqtimer.h>
#include <tqscrollbar.h>
#include <tqdragobject.h>

#include <tdepopupmenu.h>

#include "Character.h"

class TQLabel;
class TQTimer;

extern unsigned short vt100_graphics[32];

namespace Konsole
{

class KonsoleApp;
class Screen;

class TerminalDisplay : public TQFrame
// a widget representing attributed text
{
   TQ_OBJECT
   

  friend class KonsoleApp;
public:

    TerminalDisplay(TQWidget *parent=nullptr, const char *name=nullptr);
    virtual ~TerminalDisplay();

    void setBlendColor(const TQRgb color) { m_blendColor = color; }

    void setDefaultBackColor(const TQColor& color);
    TQColor getDefaultBackColor();

    const ColorEntry* colorTable() const;
    void              setColorTable(const ColorEntry table[]);

    void setScrollBarPosition(int loc);
    int  scrollBarPosition() { return m_scrollBarPosition; }
    enum { SCRNONE=0, SCRLEFT=1, SCRRIGHT=2 };

    void setScroll(int cursor, int lines);
    void doScroll(int lines);

    bool blinkingCursorEnabled() { return m_allowBlinkingCursor; }
    void setBlinkingCursorEnabled(bool blink);

    void setCtrlRequiredForDrag(bool enable) { m_ctrlRequiredForDrag=enable; }
    bool ctrlRequiredForDrag() { return m_ctrlRequiredForDrag; }

    void setCutToBeginningOfLine(bool enable) { m_cutToBeginningOfLine=enable; }
    bool cutToBeginningOfLine() { return m_cutToBeginningOfLine; }

    void setLineSpacing(uint);
    uint lineSpacing() const;

    void emitSelection(bool useXselection,bool appendReturn);
    void emitText(TQString text);

    void setImage(const Character* const newimg, int lines, int columns);
    void setLineWrapped(TQBitArray line_wrapped) { m_line_wrapped=line_wrapped; }

    void setCursorPos(const int curx, const int cury);

    int  lines()   { return m_lines;   }
    int  columns() { return m_columns; }

    int  fontHeight()   { return m_fontHeight;   }
    int  fontWidth()    { return m_fontWidth; }
    
    void calcGeometry();
    void propagateSize();
    void updateImageSize();
    void setSize(int cols, int lins);
    void setFixedSize(int cols, int lins);
    TQSize sizeHint() const;

    void setWordCharacters(TQString wc);
    TQString wordCharacters() { return m_wordCharacters; }

    void setBellMode(int mode);
    int bellMode() { return m_bellMode; }
    enum { BELLSYSTEM=0, BELLNOTIFY=1, BELLVISUAL=2, BELLNONE=3 };
    void bell(bool visibleSession, TQString message);

    void setSelection(const TQString &t);

    /** 
     * Reimplemented.  Has no effect.  Use setVTFont() to change the font
     * used to draw characters in the display.
     */
    virtual void setFont(const TQFont &);

    /** Returns the font used to draw characters in the display */
    TQFont getVTFont() { return font(); }

    /** 
     * Sets the font used to draw the display.  Has no effect if @p font
     * is larger than the size of the display itself.    
     */
    void setVTFont(const TQFont& font);

    /** Changes font size by 1 point */
    void increaseFontSize();
    void decreaseFontSize();

    void setUsesMouseTracking(bool on);
    static void setAntialias( bool enable ) { s_antialiasText = enable; }
    static bool antialias()                 { return s_antialiasText;   }
    static void setStandalone( bool standalone ) { s_standalone = standalone; }
    static bool standalone()                { return s_standalone;   }

    void setShowTerminalSizeHint(bool on) { m_showTerminalSizeHint=on; }
    bool showTerminalSizeHint() { return m_showTerminalSizeHint; }
    void setTerminalSizeStartup(bool on) { m_terminalSizeStartup=on; }

    void setBidiEnabled(bool set) { m_bidiEnabled=set; }
    bool isBidiEnabled() { return m_bidiEnabled; }
    
    void printContent(TQPainter &paint, bool friendly, bool exact);

    void setRimWidth(int rim) { m_rimX=rim; m_rimY=rim; }

    void setScreen(int num, Screen *scr) { m_screenIndex = num & 0x01; m_screen = scr; }

public slots:

    void setSelectionEnd();
    void copyToClipboard();
    void pasteFromClipboard();
    void pasteFromX11Selection();
    void setBracketedPasteMode(bool on) { m_bracketedPasteMode = on; }
    void onClearSelection();

signals:

    void keyPressedSignal(TQKeyEvent *e);
    void mouseSignal(int cb, int cx, int cy, int eventType);
    void changedFontMetricSignal(int height, int width);
    void changedContentSizeSignal(int height, int width);
    void changedHistoryCursor(int value);
    void configureRequest( TerminalDisplay*, int state, int x, int y );

    void copySelectionSignal();
    void clearSelectionSignal();
    void beginSelectionSignal( const int x, const int y, const bool columnmode );
    void extendSelectionSignal( const int x, const int y );
    void endSelectionSignal(const bool preserve_line_breaks);
    void isBusySelecting(bool);
    void checkIsSelected(const int x, const int y, bool &selected /* result */);
    void sendStringToEmu(const char*);

protected:

    virtual void styleChange( TQStyle& );

    bool eventFilter( TQObject *, TQEvent * );
    bool event( TQEvent * );

    void drawCharacters(TQPainter &paint, int x, int y,
                       TQString& str, const Character *attr);

    void drawTextFragment(TQPainter &paint, TQRect rect,
                     TQString& str, const Character *attr, bool pm, bool clear);
    void paintEvent( TQPaintEvent * );

    void drawTerminalContents(TQPainter &paint, const TQRect &rect, bool pm=false);

    void resizeEvent(TQResizeEvent*);

    void fontChange(const TQFont &font);
    void frameChanged();

    void mouseDoubleClickEvent(TQMouseEvent* ev);
    void mousePressEvent( TQMouseEvent* );
    void mouseReleaseEvent( TQMouseEvent* );
    void mouseMoveEvent( TQMouseEvent* );
    void extendSelection( TQPoint pos );
    void wheelEvent( TQWheelEvent* );

    void focusInEvent( TQFocusEvent * );
    void focusOutEvent( TQFocusEvent * );
    bool focusNextPrevChild( bool next );
    // Dnd
    void dragEnterEvent(TQDragEnterEvent* event);
    void dropEvent(TQDropEvent* event);
    void doDrag();
    enum DragState { diNone, diPending, diDragging };

    struct DragInfo {
      DragState       state;
      TQPoint          start;
      TQTextDrag       *dragObject;
    } m_dragInfo;

    virtual int charClass(uint16_t) const;

    void clearImage();

    void mouseTripleClickEvent(TQMouseEvent* ev);

    void imStartEvent( TQIMEvent *e );
    void imComposeEvent( TQIMEvent *e );
    void imEndEvent( TQIMEvent *e );

protected slots:

    void scrollBarValueChanged(int value);
    void blinkTextEvent();
    void blinkCursorEvent();

private:

//    TQChar (*fontMap)(TQChar); // possible vt100 font extension

    bool m_fixedFont; // has fixed pitch
    int  m_fontHeight;     // height
    int  m_fontWidth;     // width
    int  m_fontAscent;     // ascend

    int m_contentLeft;    // offset
    int m_contentTop;    // offset

    // Required to handle mouse wheel events correctly in all cases
		int m_screenIndex;    // Screen number (0 or 1)
		Screen *m_screen;  // Pointer to current screen. No ownership!!

    int m_lines;
    int m_columns;
    int m_contentHeight;
    int m_contentWidth;
    Character *m_image; // [m_lines][m_columns]
    int m_imageSize;
    TQBitArray m_line_wrapped;

    ColorEntry m_colorTable[TABLE_COLORS];
    TQColor m_defaultBgColor;

    bool m_resizing;
    bool m_showTerminalSizeHint;
		bool m_terminalSizeStartup;
    bool m_bidiEnabled;
    bool m_usesMouseTracking;
    bool m_bracketedPasteMode;

    void makeImage();

    TQPoint m_iPntSel; // initial selection point
    TQPoint m_pntSel; // current selection point
    TQPoint m_tripleSelBegin; // help avoid flicker
    int    m_actSel; // selection state
    bool    m_wordSelectionMode;
    bool    m_lineSelectionMode;
    bool    m_preserveLineBreaks;
    bool    m_columnSelectionMode;

    TQClipboard*    m_clipboard;
    TQScrollBar* m_scrollBar;
    int         m_scrollBarPosition;
    TQString     m_wordCharacters;
    TQTimer      m_bellTimer; //used to rate-limit bell events.  started when a bell event occurs,
                           //and prevents further bell events until it stops
    int         m_bellMode;

    bool m_textBlinking;   // hide text in paintEvent
    bool m_hasTextBlinker; // has characters to blink
    bool m_cursorBlinking;     // hide cursor in paintEvent
    bool m_allowBlinkingCursor;  // has blinking cursor enabled
    bool m_ctrlRequiredForDrag;           // require Ctrl key for drag
    bool m_cutToBeginningOfLine; // triple click only selects forward
    bool m_isBlinkEvent; // paintEvent due to blinking.
    bool m_isPrinting; // Paint job is intended for printer
    bool m_printerFriendly; // paint printer friendly, save ink
    bool m_printerBold; // Use a bold font instead of overstrike for bold
    bool m_isFixedSize; //Columns / lines are locked.
    TQTimer* m_blinkTextTimer;  // active when has a character to blink
    TQTimer* m_blinkCursorTimer;  // active when blinking cursor is allowed

    TDEPopupMenu* m_drop;
    TQString m_dropText;
    int m_dndFileCount;

    bool m_possibleTripleClick;  // is set in mouseDoubleClickEvent and deleted
                               // after TQApplication::doubleClickInterval() delay

    static bool s_antialiasText;   // do we antialias or not
    static bool s_standalone;  // are we part of a standalone konsole?

    TQFrame *m_resizeWidget;
    TQLabel *m_resizeLabel;
    TQTimer *m_resizeTimer;

    uint m_lineSpacing;

    TQRect       m_cursorRect; //for quick changing of cursor

    TQPoint m_configureRequestPoint;  // remember right mouse button click position
    bool m_colorsSwapped; // true during visual bell

    // the rim should normally be 1, 0 only when running in full screen mode.
    int m_rimX;      // left/right rim width
    int m_rimY;      // top/bottom rim high
    TQSize m_size;

    TQString m_imPreeditText;
    int m_imPreeditLength;
    int m_imStart;
    int m_imStartLine;
    int m_imEnd;
    int m_imSelStart;
    int m_imSelEnd;
    int m_cursorLine;
    int m_cursorCol;
    bool m_isIMEdit;
    bool m_isIMSel;

    TQRgb m_blendColor;
 
private slots:
    void dropMenuActivated(int item);
    void swapFGBGColors();
    void tripleClickTimeout();  // resets m_possibleTripleClick
};

}

#endif
