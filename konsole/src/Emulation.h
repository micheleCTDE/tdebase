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

#include "TerminalDisplay.h"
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

/**
 * Base class for terminal emulation back-ends.
 *
 * The back-end is responsible for decoding an incoming character stream and
 * producing an output image of characters.
 *
 * When input from the terminal is received, the receiveData() slot should be called with
 * the data which has arrived. The emulation will process the data and update the
 * screen image accordingly. The codec used to decode the incoming character stream
 * into the unicode characters used internally can be specified using setCodec().
 *
 * Two screens are maintained: the primary screen used by most programs and the
 * alternate screen used by full-screen applications. setScreen() selects the
 * active one. The size of each screen can be changed with setImageSize() and
 * the amount of output history retained depends on the history type set with
 * setHistory().
 *
 * This class also converts input from the connected widget into a character
 * stream. Key presses received by onKeyPress() are translated using KeyTrans
 * and emitted through sendData(). Terminal activity and alerts are reported
 * to the session with notifySessionState() and the NOTIFY* constants.
 *
 * The emulation maintains certain state information which changes depending on the
 * input received.  The emulation can be reset back to its starting state by calling
 * reset().
 *
 * The emulation also maintains an activity state, which specifies whether
 * terminal is currently active (when data is received), normal
 * (when the terminal is idle or receiving user input) or trying to alert
 * the user (also known as a 'Bell' event). The notifySessionState() signal
 * is emitted whenever the activity state is set. This can be used to determine
 * how long the emulation has been active/idle for and also respond to
 * a 'bell' event in different ways.
 *
 * The resulting image is pushed to the associated TerminalDisplay by showBulk().
 * Refreshing is timer-driven: bufferedUpdate() starts two timers, one restarted
 * for every incoming batch of data and a second one which is never restarted
 * if already active. The first timer coalesces rapid output into a single refresh,
 * while the second guarantees that continuous output is displayed at a minimum
 * fixed rate.
 */
class Emulation : public TQObject
{
    TQ_OBJECT

  public:
    Emulation(TerminalDisplay *gui);
    ~Emulation() override;

    Emulation(const Emulation&) = delete;
    Emulation& operator=(const Emulation&) = delete;

    /** Replaces the GUI widget associated with this emulation with @p newgui. */
    virtual void changeGUI(TerminalDisplay *newgui);

    //// Image and history

    /** Returns the size of the screen image which the emulation produces */
    TQSize imageSize() const;

    /** Returns the total number of lines, including those kept in history. */
    int lineCount() const;

    /**
     * Sets the @p history store used by this emulation. When new lines are
     * added to the output, older lines at the top of the screen are
     * transferred to a history store.
     *
     * The number of lines which are kept and the storage location depend
     * on the type of store.
     */
    void setHistory(const HistoryType &history);

    /**
     * Clears the history of the primary screen without changing the visible
     * screen, cursor position, rendition or modes. The alternate screen's
     * history is not affected.
     */
    void clearHistory();

    /** Returns the history store used by this emulation. See setHistory(). */
    const HistoryType& history() const;

    /** Writes the history of the current screen into @p stream. */
    void streamHistory(TQTextStream *stream);

    /** Returns the codec used to decode incoming characters. */
    const TQTextCodec* codec() const { return m_codec; }

    /** Sets the codec used to decode incoming characters. */
    void setCodec(const TQTextCodec *codec);

    //// Searching

    /** Resets the position used by findTextNext(). */
    virtual void findTextBegin();

    /**
     * Searches the current screen and its history for @p str.
     * @param forward If true, search forwards from the current position,
     * otherwise search backwards.
     * @param caseSensitive Whether the search is case sensitive.
     * @param regExp Whether @p str should be treated as a regular expression.
     */
    virtual bool findTextNext(const TQString &str, bool forward, bool caseSensitive, bool regExp);

    /** Enables handling the Meta key as Alt. */
    void setMetaKeyMode(bool mode) { m_metaKeyMode = mode; }

    /** Sets the connection state of the emulation. */
    virtual void setConnect(bool c);

    /** Returns whether the emulation is connected to its widget. */
    bool isConnected() const { return m_connected; }

    /** Returns whether a terminal program requested bracketed paste mode. */
    bool programBracketedPasteMode() const { return m_bracketedPasteMode; }

    /** Returns true if the current codec is UTF-8. */
    bool utf8() const { return m_codec->mibEnum() == 106; }

    /** Returns the special character used for erasing. */
    virtual char eraseChar() const;

    /** Enables or disables forwarding key presses from the widget. */
    virtual void setListenToKeyPress(bool l);

    /** Selects key bindings by their numeric index. */
    void setKeyBindings(int index);

    /** Selects key bindings by their identifier. */
    void setKeyBindings(const TQString &id);

    /** Returns the numeric index of the current key bindings. */
    int keyBindingsIndex() const;

    /** Returns the identifier of the current key bindings. */
    TQString keyBindings() const;

    /** Copies the current image into history and clears the screen. */
    virtual void clearEntireScreen() = 0;

    /** Resets the state of the terminal. */
    virtual void reset() = 0;

  public slots:

    /** Changes the size of both screens to @p lines by @p columns. */
    virtual void setImageSize(int lines, int columns);

    /** Moves the displayed history position to @p cursor. */
    virtual void onHistoryCursorChange(int cursor);

    /** Translates a key press into a byte sequence for the terminal process. */
    virtual void onKeyPress(TQKeyEvent *event);

    /**
     * Converts information about a mouse event into an xterm-compatible escape
     * sequence and emits the character sequence via sendString().
     * @p buttons reports the active mouse buttons
     * @p column and @p line are 1-based indexes.
     * @p eventType indicates a press (0), motion (1), or release (2).
     */
    virtual void sendMouseEvent(int buttons, int column, int line, int eventType) = 0;

    /**
     * Emits a sequence of characters through a TQt signal
     * @param s the sequence to emit
     */
    virtual void sendString(const char *s) = 0;

    /** Clears the current selection. */
    virtual void clearSelection();

    /**
     * Selects all text on the current screen.
     * If @p wholeHistory is true, the history is selected as well.
     */
    virtual void selectAll(bool wholeHistory = true);

    /** Copies the current selection to the clipboard. */
    virtual void copySelection();

    /** Returns the currently selected text. */
    virtual TQString getSelection();

    /**
     * Starts a selection at column @p x, line @p y.
     * @param columnmode If true, the selection is column (block) shaped.
     */
    virtual void onSelectionBegin(const int x, const int y, const bool columnmode);

    /** Extends the current selection to column @p x, line @p y. */
    virtual void onSelectionExtend(const int x, const int y);

    /** Copies the selected text into the widget's selection buffer. */
    virtual void setSelection(const bool preserve_line_breaks);

    /** Tracks whether the widget is in the middle of selecting text. */
    virtual void isBusySelecting(bool busy);

    /** Checks whether the character at column @p x, line @p y is selected. */
    virtual void checkIsSelected(const int x, const int y, bool &selected);

    /**
     * Processes a stream of characters received from the terminal program.
     * The buffer is decoded with the current codec and each unicode character
     * is passed to receiveChars(). A refresh is scheduled with bufferedUpdate().
     */
    void receiveData(const char *txt, int len);

  signals:

    /** Requests the pty flow-control lock state. */
    void lockPty(bool);

    /** Requests that the pty use UTF-8 I/O mode. */
    void useUtf8(bool);

    /** A buffer of data is ready for the terminal process's standard input. */
    void sendData(const char *txt, int len);

    /** The image size changed. Note the parameter order: columns, lines. */
    void ImageSizeChanged(int columns, int lines);

    /** Requests a change of the terminal's column count. */
    void changeColumns(int columns);

    /** Requests a change of the terminal's image size. */
    void changeImageSize(int columns, int lines);

    /** DEPRECATED: unused and will be removed in R14.2.0. */
    void changeTitle(int arg, const char* str);

    /** Reports an activity state: NOTIFYNORMAL, NOTIFYBELL, NOTIFYACTIVITY or NOTIFYSILENCE. */
    void notifySessionState(int state);

    /** Emitted when the special ZModem download sequence is detected. */
    void zmodemDownloadDetected();

    /** Requests a change of the session's tab text color. */
    void changeTabTextColor(int color);

    /** Emitted when a program enables or disables bracketed paste mode. */
    void programBracketedPasteModeChanged(bool bracketedPasteMode);

  protected:

    enum EmulationCodec
    {
        LocaleCodec = 0,
        Utf8Codec = 1
    };

    /** Enables the specified @p mode. */
    virtual void setMode(int) = 0;

    /** Disables the specified @p mode. */
    virtual void resetMode(int) = 0;

    /**
     * Processes an incoming unicode character. See Emulation::receiveData().
     * @param cc A unicode character code.
     */
    virtual void receiveChars(int cc);

    /** Switches between the primary (0) and alternate (1) screens. */
    void setScreen(int index);

    /** Selects the locale or UTF-8 codec. */
    void setCodec(EmulationCodec codec);

    TQGuardedPtr<TerminalDisplay> m_gui; // guarded pointer to the attached TerminalDisplay
    Screen *m_currentScreen;      // points to one of m_screen[]
    Screen *m_screen[2];          // 0 = primary screen, 1 = alternate screen
                                  
    bool m_connected;             // communicate with widget
    bool m_listenToKeyPress;      // listen to input
    bool m_metaKeyMode;           // true -> meta key is handled as Alt

    // the codec used to decode incoming characters
    const TQTextCodec *m_codec;
    TQTextDecoder *m_decoder;

    KeyTrans *m_keyTranslator; // the keyboard layout

  private slots:

    /** Pushes the current screen image to the attached widget. */
    void showBulk();

    /** Tracks programBracketedPasteModeChanged(). */
    void bracketedPasteModeChanged(bool bracketedPasteMode);

  private:

    /** Connect/disconnect from a widget. */
    void connectGUI();
    void disconnectGUI();

    /**
     * Schedules an update of the attached widget.
     * Repeated calls in close succession result in a single refresh.
     */
    void bufferedUpdate();

    // The first timer is restarted for each batch of output, the second one
    // guarantees a refresh at a minimum fixed rate even during continuous output.
    TQTimer m_bulk_timer1;
    TQTimer m_bulk_timer2;

    bool m_bracketedPasteMode;
    int m_findPos;
};

}

#endif
