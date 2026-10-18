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

#ifndef EMULATION_H
#define EMULATION_H

#include "TEWidget.h"
#include <tqtimer.h>
#include <stdio.h>
#include <tqtextcodec.h>
#include <tqguardedptr.h>
#include <keytrans.h>

namespace Konsole
{

class HistoryType;
class Screen;

enum { NOTIFYNORMAL=0, NOTIFYBELL=1, NOTIFYACTIVITY=2, NOTIFYSILENCE=3 };

class Emulation : public TQObject
{ TQ_OBJECT

public:

  Emulation(TEWidget* gui);
  virtual void changeGUI(TEWidget* newgui);
  ~Emulation() override;

public:
  TQSize imageSize();
  void setHistory(const HistoryType&);
  const TQTextCodec *codec() { return m_codec; }
  void setCodec(const TQTextCodec *);
  const HistoryType& history();
  void streamHistory(TQTextStream*);

  virtual void findTextBegin();
  virtual bool findTextNext( const TQString &str, bool forward, bool caseSensitive, bool regExp );

public slots: // signals incoming from TEWidget

  virtual void setImageSize(int lines, int columns);
  virtual void onHistoryCursorChange(int cursor);

  // HACK - start
          void onKeyPress(TQKeyEvent*);    // This should not be overwritten by derived classes
  virtual void doKeyPress(TQKeyEvent*);    // Instead this function should be overwritten if necessary
          void onKeyReleased(TQKeyEvent*); // This should not be overwritten by derived classes
  virtual void doKeyReleased(TQKeyEvent*); // Instead this function should be overwritten if necessary
          void onFocusIn(TQFocusEvent*);   // This should not be overwritten by derived classes
  virtual void doFocusIn(TQFocusEvent*);   // Instead this function should be overwritten if necessary
  // HACK - end
 
  virtual void clearSelection();
  virtual void selectAll(bool wholeHistory = true);
  virtual void copySelection();
  virtual TQString getSelection();
  virtual void onSelectionBegin(const int x, const int y, const bool columnmode);
  virtual void onSelectionExtend(const int x, const int y);
  virtual void setSelection(const bool preserve_line_breaks);
  virtual void isBusySelecting(bool busy);
  virtual void checkIsSelected(const int x, const int y, bool &selected);

public slots: // signals incoming from data source

  void receiveData(const char* txt,int len);

signals:

  void lockPty(bool);
  void useUtf8(bool);
  void sendData(const char* txt,int len);
  void ImageSizeChanged(int columns, int lines);
  void changeColumns(int columns);
  void changeImageSize(int columns, int lines);
  void changeTitle(int arg, const char* str);
  void notifySessionState(int state);
  void zmodemDownloadDetected();
  void changeTabTextColor(int color);
  void programBracketedPasteModeChanged(bool bracketedPasteMode);

public:

  void setMetaKeyMode(bool mode) { m_metaKeyMode = mode; }

  virtual void sendString(const char*) = 0;

  virtual void setConnect(bool c);
  bool isConnected() { return m_connected; }
  bool programBracketedPasteMode() const { return m_bracketedPasteMode; }
  
  bool utf8() { return m_codec->mibEnum() == 106; }

  virtual char eraseChar();

  virtual void setListenToKeyPress(bool l);
  void setColumns(int columns);

  void setKeyBindings(int no);
  void setKeyBindings(const TQString &id);
  int keyBindingsNo();
  TQString keyBindings();

  virtual void clearEntireScreen() =0;
  virtual void reset() =0;

protected:
  /** Sets (enables) the specified screen @p m. */
  virtual void setMode  (int) = 0;

  /** Resets (clears) the specified screen @p m. */
  virtual void resetMode(int) = 0;

  /**
   * Processes an incoming unicode character. See Emulation::receiveData()
   * @p cc A unicode character code.
   */
  virtual void receiveChars(int);


  TQGuardedPtr<TEWidget> m_gui;
  Screen* m_currentScreen; // referes to one `screen'
  Screen* m_screen[2];     // 0 = primary, 1 = alternate
  void setScreen(int n);   // set `m_currentScreen' to `m_screen[n]'

  bool   m_connected;         // communicate with widget
  bool   m_listenToKeyPress;  // listen to input
  bool   m_metaKeyMode;       // true -> meta key is handled as Alt
  bool   m_metaIsPressed;     // true -> the meta key has been pressed down - HACK

  void setCodec(int c); // codec number, 0 = locale, 1=utf8

  const TQTextCodec* m_codec;
  TQTextDecoder* m_decoder;

  KeyTrans* m_keyTranslator;

// refreshing related material.
// this is localized in the class.
private slots: // triggered by timer

  void showBulk();
  void bracketedPasteModeChanged(bool bracketedPasteMode);

private:

  void connectGUI();

  void bufferedUpdate();

private:

  TQTimer m_bulk_timer1;
  TQTimer m_bulk_timer2;
  
  bool   m_bracketedPasteMode;
  int    m_findPos;
};

}

#endif
