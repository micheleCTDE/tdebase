/*
    This file is part of Konsole, an X terminal.
    Copyright (C) 1996 by Matthias Ettrich <ettrich@kde.org>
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

#include <kdebug.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <tqregexp.h>
#include <tqclipboard.h>
#include <tqapplication.h>

#include <assert.h>

#include "Emulation.h"
#include "TEHistory.h"
#include "Screen.h"
#include "TerminalDisplay.h"

namespace Konsole
{

Emulation::Emulation(TerminalDisplay *w)
  : m_gui(w),
    m_currentScreen(nullptr),
    m_connected(false),
    m_listenToKeyPress(false),
    m_metaKeyMode(false),
    m_codec(nullptr),
    m_decoder(nullptr),
    m_keyTranslator(nullptr),
    m_bracketedPasteMode(false),
    m_findPos(-1)
{
  m_screen[0] = new Screen(m_gui->lines(), m_gui->columns());
  m_screen[1] = new Screen(m_gui->lines(), m_gui->columns());
  m_currentScreen = m_screen[0];

  TQObject::connect(&m_bulk_timer1, TQ_SIGNAL(timeout()), this, TQ_SLOT(showBulk()));
  TQObject::connect(&m_bulk_timer2, TQ_SIGNAL(timeout()), this, TQ_SLOT(showBulk()));
  TQObject::connect(this, TQ_SIGNAL(programBracketedPasteModeChanged(bool)),
          this, TQ_SLOT(bracketedPasteModeChanged(bool)));
  connectGUI();
  setKeyBindings(0); // Default key bindings
}

void Emulation::bracketedPasteModeChanged(bool bracketedPasteMode)
{
  m_bracketedPasteMode = bracketedPasteMode;
}

void Emulation::connectGUI()
{
  TQObject::connect(m_gui, TQ_SIGNAL(changedHistoryCursor(int)),
          this, TQ_SLOT(onHistoryCursorChange(int)));
  TQObject::connect(m_gui, TQ_SIGNAL(keyPressedSignal(TQKeyEvent*)),
          this, TQ_SLOT(onKeyPress(TQKeyEvent*)));
  TQObject::connect(m_gui, TQ_SIGNAL(beginSelectionSignal(const int,const int,const bool)),
          this, TQ_SLOT(onSelectionBegin(const int,const int,const bool)) );
  TQObject::connect(m_gui, TQ_SIGNAL(extendSelectionSignal(const int,const int)),
          this, TQ_SLOT(onSelectionExtend(const int,const int)) );
  TQObject::connect(m_gui, TQ_SIGNAL(endSelectionSignal(const bool)),
          this, TQ_SLOT(setSelection(const bool)) );
  TQObject::connect(m_gui, TQ_SIGNAL(copySelectionSignal()),
          this, TQ_SLOT(copySelection()) );
  TQObject::connect(m_gui, TQ_SIGNAL(clearSelectionSignal()),
          this, TQ_SLOT(clearSelection()) );
  TQObject::connect(m_gui, TQ_SIGNAL(isBusySelecting(bool)),
          this, TQ_SLOT(isBusySelecting(bool)) );
  TQObject::connect(m_gui, TQ_SIGNAL(checkIsSelected(const int, const int, bool &)),
          this, TQ_SLOT(checkIsSelected(const int, const int, bool &)) );
}

void Emulation::disconnectGUI()
{
  TQObject::disconnect(m_gui, TQ_SIGNAL(changedHistoryCursor(int)),
          this, TQ_SLOT(onHistoryCursorChange(int)));
  TQObject::disconnect(m_gui, TQ_SIGNAL(keyPressedSignal(TQKeyEvent*)),
          this, TQ_SLOT(onKeyPress(TQKeyEvent*)));
  TQObject::disconnect(m_gui, TQ_SIGNAL(beginSelectionSignal(const int,const int,const bool)),
          this, TQ_SLOT(onSelectionBegin(const int,const int,const bool)) );
  TQObject::disconnect(m_gui, TQ_SIGNAL(extendSelectionSignal(const int,const int)),
          this, TQ_SLOT(onSelectionExtend(const int,const int)) );
  TQObject::disconnect(m_gui, TQ_SIGNAL(endSelectionSignal(const bool)),
          this, TQ_SLOT(setSelection(const bool)) );
  TQObject::disconnect(m_gui, TQ_SIGNAL(copySelectionSignal()),
          this, TQ_SLOT(copySelection()) );
  TQObject::disconnect(m_gui, TQ_SIGNAL(clearSelectionSignal()),
          this, TQ_SLOT(clearSelection()) );
  TQObject::disconnect(m_gui, TQ_SIGNAL(isBusySelecting(bool)),
          this, TQ_SLOT(isBusySelecting(bool)) );
  TQObject::disconnect(m_gui, TQ_SIGNAL(checkIsSelected(const int, const int, bool &)),
          this, TQ_SLOT(checkIsSelected(const int, const int, bool &)) );
}

void Emulation::changeGUI(TerminalDisplay *newgui)
{
  if (!newgui || static_cast<TerminalDisplay*>(m_gui) == newgui)
  {
    return;
  }

  if (m_gui)
  {
    disconnectGUI();
  }
  m_gui = newgui;
  connectGUI();
}

Emulation::~Emulation()
{
  delete m_screen[0];
  delete m_screen[1];
  delete m_decoder;
}

void Emulation::setScreen(int index)
{
  Screen *oldScreen = m_currentScreen;
  m_currentScreen = m_screen[index & 1];
  m_gui->setScreen(index & 1, m_currentScreen);
  if (m_currentScreen != oldScreen)
  {
    oldScreen->setBusySelecting(false);
  }
}

void Emulation::setHistory(const HistoryType &history)
{
  m_screen[0]->setScroll(history);

  if (!m_connected)
  {
    return;
  }
  showBulk();
}

const HistoryType& Emulation::history() const
{
  return m_screen[0]->getScroll();
}

void Emulation::clearHistory()
{
  // Always clear the primary screen's history, even when the
  // alternate screen is currently active.
  m_screen[0]->setScroll(m_screen[0]->getScroll(), false);

  if (m_connected)
  {
    bufferedUpdate();
  }
}

void Emulation::setCodec(const TQTextCodec *codec)
{
  m_codec = codec;
  delete m_decoder;
  m_decoder = m_codec->makeDecoder();
  emit useUtf8(utf8());
}

void Emulation::setCodec(EmulationCodec codec)
{
  setCodec(codec == Utf8Codec ? TQTextCodec::codecForName("utf8")
                              : TQTextCodec::codecForLocale());
}

void Emulation::setKeyBindings(int index)
{
  m_keyTranslator = KeyTrans::find(index);
}

void Emulation::setKeyBindings(const TQString &id)
{
  m_keyTranslator = KeyTrans::find(id);
}

TQString Emulation::keyBindings() const
{
  return m_keyTranslator->id();
}

int Emulation::keyBindingsIndex() const
{
  return m_keyTranslator->numb();
}

// Process application unicode input to terminal; this is a trivial scanner.
void Emulation::receiveChars(int c)
{
  c &= 0xff;
  switch (c)
  {
    case '\b' : m_currentScreen->backSpace();         break;
    case '\t' : m_currentScreen->tab();               break;
    case '\n' : m_currentScreen->newLine();           break;
    case '\r' : m_currentScreen->toStartOfLine();     break;
    case 0x07 : emit notifySessionState(NOTIFYBELL);  break;
    default   : m_currentScreen->displayCharacter(c); break;
  };
}

void Emulation::onKeyPress(TQKeyEvent *event)
{
  if (!m_listenToKeyPress)
  {
    return; // someone else gets the keys
  }

  emit notifySessionState(NOTIFYNORMAL);

  if (m_currentScreen->getHistCursor() != m_currentScreen->getHistLines() && !event->text().isEmpty())
  {
    m_currentScreen->setHistCursor(m_currentScreen->getHistLines());
  }
  if (!event->text().isEmpty())
  {
    // A block of text
    // Note that the text is proper unicode.
    // We should do a conversion here, but since this
    // routine will never be used, we simply emit plain ascii.
    emit sendData(TQString(event->text()).ascii(), event->text().length());
  }
  else if (event->ascii() > 0)
  {
    unsigned char c[1];
    c[0] = event->ascii();
    emit sendData((char*)c, 1);
  }
}

void Emulation::receiveData(const char *s, int len)
{
  emit notifySessionState(NOTIFYACTIVITY);

  bufferedUpdate();

  TQString decoded;
  for (int i = 0; i < len; i++)
  {
    // If we get a control code halfway a multi-byte sequence,
    // flush the pending sequence and continue with the control code.
    if ((unsigned char)s[i] < 32)
    {
      if (decoded.isEmpty())
      {
        // Flush pending multibyte sequence.
        TQString tmp;
        while (tmp.isEmpty())
        {
          tmp = m_decoder->toUnicode(" ", 1);
        }
      }

      receiveChars((unsigned char)s[i]);
      if (s[i] == '\030' && (len - i - 1 > 3) && (strncmp(s + i + 1, "B00", 3) == 0))
      {
        emit zmodemDownloadDetected();
      }

      continue;
    }

    // Otherwise, bulk decode until the next control code.
    int last = i;
    while (last + 1 < len && (unsigned char)s[last + 1] >= 32)
    {
      ++last;
    }

    decoded = m_decoder->toUnicode(&s[i], last - i + 1);
    const int decodedLength = decoded.length();
    for (int j = 0; j < decodedLength; ++j)
    {
      if (decoded[j].category() == TQChar::Mark_NonSpacing)
      {
        m_currentScreen->compose(decoded.mid(j, 1));
      }
      else
      {
        receiveChars(decoded[j].unicode());
      }
    }
    i = last;
  }
}

void Emulation::onSelectionBegin(const int x, const int y, const bool columnmode)
{
  if (!m_connected)
  {
    return;
  }
  m_currentScreen->setSelectionStart(x, y, columnmode);
  showBulk();
}

void Emulation::onSelectionExtend(const int x, const int y)
{
  if (!m_connected)
  {
    return;
  }
  m_currentScreen->setSelectionEnd(x, y);
  showBulk();
}

void Emulation::setSelection(const bool preserve_line_breaks)
{
  if (!m_connected)
  {
    return;
  }
  TQString selected = m_currentScreen->selectedText(preserve_line_breaks);
  if (!selected.isNull())
  {
    m_gui->setSelection(selected);
  }
}

void Emulation::isBusySelecting(bool busy)
{
  if (!m_connected)
  {
    return;
  }
  m_currentScreen->setBusySelecting(busy);
}

void Emulation::checkIsSelected(const int x, const int y, bool &selected)
{
  if (!m_connected)
  {
		selected = false;
    return;
  }
  selected = m_currentScreen->isSelected(x, y);
}

void Emulation::clearSelection()
{
  if (!m_connected)
  {
    return;
  }
  m_currentScreen->clearSelection();
  showBulk();
}

void Emulation::selectAll(bool wholeHistory)
{
  if (!m_connected)
  {
    return;
  }
  m_currentScreen->selectAll(wholeHistory);
  showBulk();
  setSelection(true);
}

void Emulation::copySelection()
{
  if (!m_connected)
  {
    return;
  }
  TQString selected = m_currentScreen->selectedText(true);
  TQApplication::clipboard()->setText(selected);
}

TQString Emulation::getSelection()
{
  if (m_connected)
  {
    return m_currentScreen->selectedText(true);
  }
  return TQString::null;
}

void Emulation::streamHistory(TQTextStream *stream)
{
  m_currentScreen->streamHistory(stream);
}

void Emulation::findTextBegin()
{
  m_findPos = -1;
}

static bool lineMatches(const TQString &line, const TQString &str, bool caseSensitive, bool regExp)
{
  if (regExp)
  {
    return line.find(TQRegExp(str, caseSensitive)) != -1;
  }
  return line.find(str, 0, caseSensitive) != -1;
}

bool Emulation::findTextNext(const TQString &str, bool forward, bool caseSensitive, bool regExp)
{
  const int totalLines = lineCount();
  int foundLine = -1;

  if (forward)
  {
    for (int i = (m_findPos == -1 ? 0 : m_findPos + 1); i < totalLines; ++i)
    {
      if (lineMatches(m_currentScreen->getHistoryLine(i), str, caseSensitive, regExp))
      {
        foundLine = i;
        break;
      }
    }
  }
  else
  {
    for (int i = (m_findPos == -1 ? totalLines : m_findPos - 1); i >= 0; --i)
    {
      if (lineMatches(m_currentScreen->getHistoryLine(i), str, caseSensitive, regExp))
      {
        foundLine = i;
        break;
      }
    }
  }

  if (foundLine == -1)
  {
    return false;
  }

  m_findPos = foundLine;
  if (foundLine > m_currentScreen->getHistLines())
  {
    m_currentScreen->setHistCursor(m_currentScreen->getHistLines());
  }
  else
  {
    m_currentScreen->setHistCursor(foundLine);
  }
  showBulk();
  return true;
}

void Emulation::showBulk()
{
  m_bulk_timer1.stop();
  m_bulk_timer2.stop();

  if (m_connected)
  {
    // Push the current screen image and cursor position to the widget.
    Character *image = m_currentScreen->getCookedImage();
    m_gui->setImage(image, m_currentScreen->getLines(), m_currentScreen->getColumns());
    m_gui->setCursorPos(m_currentScreen->getCursorX(), m_currentScreen->getCursorY());
    free(image);
    // TODO: Check that this does not trigger another draw event here.
    m_gui->setLineWrapped(m_currentScreen->getCookedLineWrapped());
    m_gui->setScroll(m_currentScreen->getHistCursor(), m_currentScreen->getHistLines());
  }
}

void Emulation::bufferedUpdate()
{
  // The first timer is restarted for every batch of data, so rapid updates
  // collapse into a single refresh. The second one guarantees that output is
  // still displayed at a fixed rate during continuous activity.
  m_bulk_timer1.start(10, true);
  if (!m_bulk_timer2.isActive())
  {
    m_bulk_timer2.start(40, true);
  }
}

void Emulation::setConnect(bool c)
{
  m_connected = c;
  if (m_connected)
  {
    showBulk();
  }
}

char Emulation::eraseChar() const
{
  return '\b';
}

void Emulation::setListenToKeyPress(bool l)
{
  m_listenToKeyPress = l;
}

void Emulation::setImageSize(int lines, int columns)
{
  assert(lines > 0 && columns > 0);

  m_screen[0]->resizeImage(lines, columns);
  m_screen[1]->resizeImage(lines, columns);

  if (!m_connected)
  {
    return;
  }
  showBulk();
  emit ImageSizeChanged(columns, lines); // propagate event
}

TQSize Emulation::imageSize() const
{
  return TQSize(m_currentScreen->getColumns(), m_currentScreen->getLines());
}

int Emulation::lineCount() const
{
  return m_currentScreen->getLines() + m_currentScreen->getHistLines();
}

void Emulation::onHistoryCursorChange(int cursor)
{
  if (!m_connected)
  {
    return;
  }
  m_currentScreen->setHistCursor(cursor);

  bufferedUpdate();
}

}

#include "Emulation.moc"
