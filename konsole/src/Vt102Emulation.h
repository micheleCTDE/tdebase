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

#ifndef VT102EMULATION_H
#define VT102EMULATION_H

#include "TerminalDisplay.h"
#include "Screen.h"
#include "Emulation.h"
#include <stdio.h>

// DEC private modes
#define MODE_AppScreen       (MODES_SCREEN + 0)
#define MODE_AppCuKeys       (MODES_SCREEN + 1) // Application cursor keys (DECCKM)
#define MODE_AppKeyPad       (MODES_SCREEN + 2)
#define MODE_Mouse1000       (MODES_SCREEN + 3) // Send mouse X,Y position on press and release
#define MODE_Mouse1006       (MODES_SCREEN + 4) // Xterm-style extended coordinates
#define MODE_Ansi            (MODES_SCREEN + 5) // Use US Ascii for character sets G0-G3 (DECANM)
#define MODE_BracketedPaste  (MODES_SCREEN + 6) // Xterm-style bracketed paste mode
#define MODE_132Columns      (MODES_SCREEN + 7) // 80 <-> 132 column mode switch (DECCOLM)
#define MODE_Allow132Columns (MODES_SCREEN + 8) // Allow DECCOLM mode
#define MODE_total           (MODES_SCREEN + 9)

namespace Konsole
{

/**
 * Provides an xterm compatible terminal emulation based on the DEC VT102 terminal.
 * A full description of this terminal can be found at https://vt100.net/docs/vt102-ug/
 *
 * This class puts together the screens, the pty and the widget to a
 * complete terminal emulation. Beside combining it's componentes, it
 * handles the emulations's protocol.
 *
 * Various additional xterm escape sequences are supported.
 * See https://invisible-island.net/xterm/ctlseqs/ctlseqs.html for a description
 * of xterm's escape sequences.
 */
class Vt102Emulation : public Emulation
{
    TQ_OBJECT

  public:

    Vt102Emulation(TerminalDisplay *gui);
    ~Vt102Emulation() override {}

    /**
     * Replace the associated GUI widget
     * @param newgui the new GUI widget
     */
    void changeGUI(TerminalDisplay *newgui);

    virtual void onKeyPress(TQKeyEvent *event);

    /**
     * Clears the screen.
     */
    void clearEntireScreen() { m_currentScreen->clearEntireScreen(); }

    /** Resets the state of the terminal. */
    void reset();

    /** Sets the connection state of the terminal. */
    void setConnect(bool c);

    char eraseChar() const;

  signals:
    /**
     * Emitted to request change to properties like title, icon or others.
     */
    void changeTitle(int, const TQString&);

  public slots:
    /**
     * Converts information about a mouse event into an xterm-compatible escape
     * sequence and emits the character sequence via sendString().
     * @p buttons reports the active mouse buttons
     * @p column and @p line are 1-based indexes.
     * @p eventType indicates a press (0), motion (1), or release (2).
     */
    void sendMouseEvent(int buttons, int column, int line, int eventType);

    /**
     * Emits a sequence of characters through a TQt signal
     * @param s the sequence to emit
     */
    void sendString(const char *s);

  protected:
    // reimplemented from Emulation

    /** Sets (enables) the specified screen @p m. */
    void setMode(int m) override;

    /** Resets (clears) the specified screen @p m. */
    void resetMode(int m) override;

    /**
     * Processes an incoming unicode character. See Emulation::receiveData()
     * @p cc A unicode character code.
     */
    void receiveChars(int cc) override;

  private:
    /** Returns whether the specified emulation @p m mode is enabled or not. */
    bool getMode(int m) { return m_currentModes.mode[m]; }

    /**
     * Saves the state of the specified emulation @p m mode.
     * It can be restored using restoreMode().
     */
    void saveMode(int m) { m_savedModes.mode[m] = m_currentModes.mode[m]; }

    /** Restores the state of an emulation @p m mode saved by calling saveMode(). */
    void restoreMode(int m);

    /** Resets the state of the emulation modes (except MODE_Allow132Columns) */
    void resetModes();

    /** Report a decoding error while processing input. */
    void reportDecodingError();

    /**
     * Process a given token.
     * The values of @p p and q depends on the token being processed.
     */
    void processToken(int code, int p, int q);

    /** Initializes the tokenizer. */
    void initTokenizer();

    /** Resets the tokenizer. */
    void resetTokenizer();

    /** Adds the @p cc character to the current token. */
    void addToCurrentToken(int cc);

    /** Adds the @p digit to the current argument. */
    void addDigit(int digit);

    /** Adds a new parameter to the current escape sequence being processed. */
    void addArgument();

    /** Adds a new sub parameter to the current escape sequence being processed. */
    void addSubParam();

    /** Process an OSC escape sequence. */
    void OSC_sequence_handler();

    /** Sets the scroll lock status to @p lock. */
    void scrollLock(const bool lock);

    /** Toggle scroll lock status. */
    void toggleScrollLock() { scrollLock(!m_scrollLock); }

    /** Applies charset to the specific @p c character. */
    unsigned short applyCharset(unsigned short c);

    /**
     * Sets the charset for both screens.
     * @param n The charset index to set
     * @param cs The charset to use
     */
    void setCharset(int n, int cs);

    /**
     * Selects the charset to use for the current screen.
     * @param n The charset index to use
     */
    void useCharset(int n);

    /**
     * Sets the charset for both screens and select the one
     * to use for the current screen.
     * @param n The charset index to use
     * @param cs The charset to use
     */
    void setAndUseCharset(int n, int cs);

    /** Saves the cursor position and charset settings. */
    void saveCursor();

    /** Restores the cursor position and charset settings. */
    void restoreCursor();

    /** Resets the charset for the given @p screen. */
    void resetCharset(int scrno);

    /**
     * Sets the margins for scrolling the screens.
     * @param top The top line of the new scrolling margin.
     * @param bot The bottom line of the new scrolling margin.
     */
    void setMargins(int top, int bot);

    /** Resets the margins of both screens back to their defaults. */
    void setDefaultMargins();

    /** Reports the primary device attributes. */
    void reportTerminalType();

    /** Reports the secondary device attributes. */
    void reportSecondaryAttributes();

    /** Reports the device status. */
    void reportStatus();

    /** Reports the 'answer back' string. */
    void reportAnswerBack();

    /** Reports the cursor position. */
    void reportCursorPosition();

    /** Reports the terminal parameters. */
    void reportTerminalParms(int p);

    /** Clears the screen and resizes it to the specified number of columns. */
    void clearScreenAndSetColumns(int columnCount);

    //-------------------
    // class members
    //-------------------

#define MAXPBUF 80
#define MAXARGS 16

    int m_tokenBuffer[MAXPBUF];
    int m_tokenBufferPos;

    struct SubParam
    {
      int value[MAXARGS];
      int count;
    };

    struct Param
    {
      int value[MAXARGS];
      int count;
      SubParam sub[MAXARGS];
    } m_params;

    // Set of flags for each of the ASCII characters which indicates
    // what category they fall into (printable character, control, digit etc.)
    // for the purposes of decoding terminal output
    int m_charClass[256];

    struct CharCodes
    {
      // coding info
      char charset[4]; //
      int  cu_cs;      // actual charset.
      bool graphic;    // Some VT100 tricks
      bool pound  ;    // Some VT100 tricks
      bool sa_graphic; // saved graphic
      bool sa_pound;   // saved pound
    };
    CharCodes m_charset[2];

    class TerminalState
    {
      public:
        // Initializes all modes to false
        TerminalState()
        {
          memset(&mode, 0, MODE_total * sizeof(bool));
        }

        bool mode[MODE_total];
    };
    TerminalState m_currentModes;
    TerminalState m_savedModes;

    bool m_scrollLock;
};

}

#endif
