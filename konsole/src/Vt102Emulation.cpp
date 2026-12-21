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

#include "config.h"

// this allows konsole to be compiled without XKB and XTEST extensions
// even though it might be available on a particular system.
#if defined(AVOID_XKB)
#undef HAVE_XKB
#endif

#include <tdelocale.h>
#include <tdemessagebox.h>

#include "Vt102Emulation.h"
#include "TerminalDisplay.h"
#include "Screen.h"

#include <algorithm>
#include <stdio.h>
#include <unistd.h>

#include <assert.h>
#include <kdebug.h>

#if defined(HAVE_XKB)
static void scrolllock_set_off();
static void scrolllock_set_on();
#endif

namespace Konsole
{

/*
   This module consists of the following sections:
   - Constructor/Destructor
   - Incoming Bytes Event pipeline
   - Outgoing Bytes
     - Mouse Events
     - Keyboard Events
   - Modes and Charset State
   - Diagnostics
*/

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                       Constructor / Destructor                            */
/*                                                                           */
/* ------------------------------------------------------------------------- */

Vt102Emulation::Vt102Emulation(TerminalDisplay *gui) : Emulation(gui)
{
  TQObject::connect(m_gui, TQ_SIGNAL(mouseSignal(int, int, int, int)),
          this, TQ_SLOT(sendMouseEvent(int, int, int, int)));
  TQObject::connect(m_gui, TQ_SIGNAL(sendStringToEmu(const char*)),
          this, TQ_SLOT(sendString(const char*)));
  initTokenizer();
  reset();
}

void Vt102Emulation::changeGUI(TerminalDisplay *newgui)
{
  if (!newgui || static_cast<TerminalDisplay*>(m_gui) == newgui)
  {
    return;
  }

  if (m_gui)
  {
    TQObject::disconnect(m_gui, TQ_SIGNAL(mouseSignal(int, int, int, int)),
            this, TQ_SLOT(sendMouseEvent(int, int, int, int)));
    TQObject::disconnect(m_gui, TQ_SIGNAL(sendStringToEmu(const char*)),
            this, TQ_SLOT(sendString(const char*)));
  }
  Emulation::changeGUI(newgui);
  TQObject::connect(m_gui, TQ_SIGNAL(mouseSignal(int, int, int, int)),
          this, TQ_SLOT(sendMouseEvent(int, int, int, int)));
  TQObject::connect(m_gui, TQ_SIGNAL(sendStringToEmu(const char*)),
          this, TQ_SLOT(sendString(const char*)));
}

void Vt102Emulation::reset()
{
  resetTokenizer();
  resetModes();
  resetCharset(0);
  m_screen[0]->reset();
  resetCharset(1);
  m_screen[1]->reset();
  setCodec(LocaleCodec);
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                     Processing the incoming byte stream                   */
/*                                                                           */
/* ------------------------------------------------------------------------- */

/* Incoming Bytes Event pipeline

   This section deals with decoding the incoming character stream.
   Decoding means here, that the stream is first separated into `tokens'
   which are then mapped to a `meaning' provided as operations by the
   `Screen' class or by the emulation class itself.

   The pipeline proceeds as follows:

   - Tokenizing the ESC codes (receiveChars)
   - VT100 code page translation of plain characters (applyCharset)
   - Interpretation of ESC codes (processToken)

   The escape codes and their meaning are described in the
   technical reference of this program.
*/

// Tokens ------------------------------------------------------------------ --

/*
   Since the tokens are the central notion in this section, we've put them
   in front. They provide the syntactical elements used to represent the
   terminals operations as byte sequences.

   They are encoded here into a single machine word, so that we can later
   switch over them easily. Depending on the token itself, additional
   argument variables are filled with parameter values.

   The tokens are defined below:

   - CHR        - Printable characters     (32..255 but DEL (=127))
   - CTL        - Control characters       (0..31 but ESC (= 27), DEL)
   - ESC        - Escape codes of the form <ESC><CHR but '[]()+*%#'>
   - ESC_CS     - Escape codes of the form <ESC><any of '()+*%'> C
   - ESC_DE     - Escape codes of the form <ESC>'#' C
   - CSI_PS     - Escape codes of the form <ESC>'['     {Pn} ';' ...  C
   - CSI_PN     - Escape codes of the form <ESC>'['     {Pn} ';' {Pn} C
   - CSI_PR     - Escape codes of the form <ESC>'[' '?' {Pn} ';' ...  C
   - CSI_PG     - Escape codes of the form <ESC>'[' '>' {Pn} ';' ...  C
   - CSI_PE     - Escape codes of the form <ESC>'[' '!' {Pn} ';' ...  C
   - VT52       - VT52 escape codes
                  - <ESC><Chr>
                  - <ESC>'Y'{Pc}{Pc}
   - OSC        - Escape codes of the form <ESC>`]' {Pn} `;' {Text} <BEL>
                  (Note that these are handled differently to the other formats)

   The last two forms allow list of arguments. Since the elements of
   the lists are treated individually the same way, they are passed
   as individual tokens to the interpretation. Further, because the
   meaning of the parameters are names (although represented as numbers),
   they are includes within the token ('N').

*/

constexpr int token_construct(int t, int a, int n)
{
  return (((n & 0xffff) << 16) | ((a & 0xff) << 8) | (t & 0xff));
}

constexpr int token_chr()
{
  return token_construct(0, 0, 0);
}

constexpr int token_ctl(int a)
{
  return token_construct(1, a, 0);
}

constexpr int token_esc(int a)
{
  return token_construct(2, a, 0);
}

constexpr int token_esc_cs(int a, int b)
{
  return token_construct(3, a, b);
}

constexpr int token_esc_de(int a)
{
  return token_construct(4, a, 0);
}

constexpr int token_csi_ps(int a, int n)
{
  return token_construct(5, a, n);
}

constexpr int token_csi_pn(int a)
{
  return token_construct(6, a, 0);
}

constexpr int token_csi_pr(int a, int n)
{
  return token_construct(7, a, n);
}

constexpr int token_vt52(int a)
{
  return token_construct(8, a, 0);
}

constexpr int token_csi_pg(int a)
{
  return token_construct(9, a, 0);
}

constexpr int token_csi_pe(int a)
{
  return token_construct(10, a, 0);
}


// Tokenizer --------------------------------------------------------------- --

/* The tokenizer's state

   The state is represented by the buffer (m_tokenBuffer, m_tokenBufferPos),
   and accompanied by decoded arguments kept in m_params.
   Note that they are kept internal in the tokenizer.
*/

void Vt102Emulation::resetTokenizer()
{
  m_tokenBufferPos = 0;
  m_params.count = 0;
  m_params.value[0] = 0;
  m_params.value[1] = 0;
  m_params.sub[0].value[0] = 0;
  m_params.sub[0].count = 0;
}

void Vt102Emulation::addDigit(int digit)
{
  if (m_params.sub[m_params.count].count == 0)
  {
    m_params.value[m_params.count] = 10*m_params.value[m_params.count] + digit;
  }
  else
  {
    SubParam &sub = m_params.sub[m_params.count];
    sub.value[sub.count] = 10*sub.value[sub.count] + digit;
  }
}

void Vt102Emulation::addArgument()
{
  m_params.count = std::min(m_params.count+1, MAXARGS-1);
  m_params.value[m_params.count] = 0;
  m_params.sub[m_params.count].value[0] = 0;
  m_params.sub[m_params.count].count = 0;
}

void Vt102Emulation::addSubParam()
{
  SubParam &sub = m_params.sub[m_params.count];
  sub.count = std::min(sub.count+1, MAXARGS-1);
  sub.value[sub.count] = 0;
}

void Vt102Emulation::addToCurrentToken(int cc)
{
  m_tokenBuffer[m_tokenBufferPos] = cc;
  m_tokenBufferPos = std::min(m_tokenBufferPos+1, MAXPBUF-1);
}

// Character Class flags used while decoding

const int CTL = 1; // Control character
const int CHR = 2; // Printable character
const int CPN = 4; // CSI PN end character
const int DIG = 8; // Digit
const int SCS = 16; // Select Character Set
const int GRP = 32; // TODO: Document me
const int CPS = 64; // Character which indicates end of window resize

void Vt102Emulation::initTokenizer()
{
  for (int i = 0; i < 256; i++)
  {
    m_charClass[i] = 0;
  }
  for (int i = 0; i < 32; i++)
  {
    m_charClass[i] |= CTL;
  }
  for (int i = 32; i < 256; i++)
  {
    m_charClass[i] |= CHR;
  }
  for (uint8_t *s = (uint8_t*)"@ABCDEFGHILMPSTXZbcdfry"; *s; s++)
  {
    m_charClass[*s] |= CPN;
  }
  for (uint8_t *s = (uint8_t*)"0123456789"; *s; s++)
  {
    m_charClass[*s] |= DIG;
  }
  for (uint8_t *s = (uint8_t*)"()+*%"; *s; s++)
  {
    m_charClass[*s] |= SCS;
  }
  for (uint8_t *s = (uint8_t*)"()+*#[]%"; *s; s++)
  {
    m_charClass[*s] |= GRP;
  }
  // resize = \e[8;<row>;<col>t
  for (uint8_t *s = (uint8_t*)"t"; *s; s++)
  {
    m_charClass[*s] |= CPS;
  }
  resetTokenizer();
}

/* Ok, here comes the nasty part of the decoding.

   Instead of keeping an explicit state, we deduce it from the
   token scanned so far. It is then immediately combined with
   the current character to form a scanning decision.

   This is done by the following defines.

   - P is the length of the token scanned so far.
   - L (often P-1) is the position on which contents we base a decision.
   - C is a character or a group of characters (taken from 'm_charClass').

   - 'cc' is the current character
   - 's' is a pointer to the start of the token buffer
   - 'p' is the current position within the token buffer

   Note that they need to applied in proper order.
*/

#define lec(P, L, C) (p == (P) && s[(L)] == (C))
#define lun()        (p ==  1  && cc >= 32)
#define les(P, L, C) (p == (P) && s[L] < 256 && (m_charClass[s[(L)]] & (C)) == (C))
#define eec(C)       (p >=  3  && cc == (C))
#define ees(C)       (p >=  3  && cc < 256 &&    (m_charClass[  cc  ] & (C)) == (C))
#define eps(C)       (p >=  3  && s[2] != '?' && s[2] != '!' && s[2] != '>' && \
                     cc < 256 && (m_charClass[cc] & (C)) == (C))
#define epp()        (p >=  3  && s[2] == '?')
#define epe()        (p >=  3  && s[2] == '!')
#define egt()        (p >=  3  && s[2] == '>')
#define Xpe          (m_tokenBufferPos>=2 && m_tokenBuffer[1] == ']')
#define OSC          (Xpe && cc == 7)
#define ces(C)       (cc < 256 && (m_charClass[cc] & (C)) == (C) && !OSC)

#define ESC 27
#define CNTL(c) ((c)-'@')

void Vt102Emulation::receiveChars(int cc)
{
  if (cc == 127)
  {
    return; //VT100: ignore.
  }

  if (ces(CTL))
  {
    // DEC HACK ALERT! Control Characters are allowed *within* esc sequences in VT100
    // This means, they do neither a resetTokenizer nor a addToCurrentToken. Some of them, do
    // of course. Guess this originates from a weakly layered handling of the X-on
    // X-off protocol, which comes really below this level.
    if (cc == CNTL('X') || cc == CNTL('Z') || cc == ESC)
    {
      resetTokenizer(); //VT100: CAN or SUB
    }
    if (cc != ESC)
    {
      processToken(token_ctl(cc+'@'), 0, 0);
      return;
    }
  }

  addToCurrentToken(cc); // advance the state

  int *s = m_tokenBuffer;
  int  p = m_tokenBufferPos;

  if (getMode(MODE_Ansi)) // decide on proper action
  {
    if (lec(1, 0, ESC)) { return; }
    if (lec(1, 0, ESC+128))
    {
      s[0] = ESC;
      receiveChars('[');
      return;
    }
    if (les(2, 1, GRP)) { return; }
    if (OSC)
    {
      OSC_sequence_handler();
      resetTokenizer();
      return;
    }
    if (Xpe) { return; }
    if (lec(3, 2, '?')) { return; }
    if (lec(3, 2, '>')) { return; }
    if (lec(3, 2, '!')) { return; }
    if (lun())
    {
      processToken(token_chr(), applyCharset(cc), 0);
      resetTokenizer();
      return;
    }
    if (lec(2, 0, ESC))
    {
      processToken(token_esc(s[1]), 0, 0);
      resetTokenizer();
      return;
    }
    if (les(3, 1, SCS))
    {
      processToken(token_esc_cs(s[1], s[2]), 0, 0);
      resetTokenizer();
      return;
    }
    if (lec(3, 1, '#'))
    {
      processToken(token_esc_de(s[2]), 0, 0);
      resetTokenizer();
      return;
    }
    if (eps(CPN))
    {
      processToken(token_csi_pn(cc), m_params.value[0], m_params.value[1]);
      resetTokenizer();
      return;
    }
    if (eps(CPS))
    {
      // resize = \e[8;<row>;<col>t
      processToken(token_csi_ps(cc, m_params.value[0]), m_params.value[1], m_params.value[2]);
      resetTokenizer();
      return;
    }
    if (epe())
    {
      processToken(token_csi_pe(cc), 0, 0);
      resetTokenizer();
      return;
    }
    if (ees(DIG)) { addDigit(cc-'0'); return; }
    if (eec(';')) { addArgument(); return; }
    if (eec(':')) { addSubParam(); return; }

    for (int i = 0; i <= m_params.count; i++)
    {
      if (epp())
      {
        processToken(token_csi_pr(cc, m_params.value[i]), 0, 0);
      }
      else if(egt())
      {
        // special case for ESC]>0c or ESC]>c
        processToken(token_csi_pg(cc), 0, 0);
      }
      else if (cc == 'm' &&
              (m_params.value[i] == 38 || m_params.value[i] == 48 || m_params.value[i] == 58))
      {
        // CSI SGR 38/48/58
        const SubParam &sub = m_params.sub[i];
        if (!sub.count && m_params.count - i >= 4 && m_params.value[i + 1] == 2)
        {
          // ESC[ ... {38/48/58};2;<red>;<green>;<blue> ... m
          int color = (m_params.value[i + 2] << 16) | (m_params.value[i + 3] << 8) |
                  m_params.value[i + 4];
          processToken(token_csi_ps(cc, m_params.value[i]), COLOR_SPACE_RGB, color);
          i += 4;
        }
        else if (sub.count >= 5 && sub.value[1] == 2)
        {
          // ESC[ ... {38/48/58}:2:<id>:<red>:<green>:<blue> ... m
          int color = (sub.value[3] << 16) | (sub.value[4] << 8) | sub.value[5];
          processToken(token_csi_ps(cc, m_params.value[i]), COLOR_SPACE_RGB, color);
        }
        else if (sub.count == 4 && sub.value[1] == 2)
        {
          // ESC[ ... {38/48/58}:2:<red>:<green>:<blue> ... m
          int color = (sub.value[2] << 16) | (sub.value[3] << 8) | sub.value[4];
          processToken(token_csi_ps(cc, m_params.value[i]), COLOR_SPACE_RGB, color);
        }
        else if (!sub.count && m_params.count - i >= 2 && m_params.value[i + 1] == 5)
        {
          // ESC[ ... {38/48/58};5;<index> ... m
          processToken(token_csi_ps(cc, m_params.value[i]), COLOR_SPACE_256, m_params.value[i + 2]);
          i += 2;
        }
        else if (sub.count >= 2 && sub.value[1] == 5)
        {
          // ESC[ ... {38/48/58}:5:<index> ... m
          processToken(token_csi_ps(cc, m_params.value[i]), COLOR_SPACE_256, sub.value[2]);
        }
        else
        {
          // Unsupported extended color form: fall back to plain SGR handling.
          processToken(token_csi_ps(cc, m_params.value[i]), 0, 0);
        }
      }
      else
      {
        processToken(token_csi_ps(cc, m_params.value[i]), 0, 0);
      }
    }
    resetTokenizer();
  }
  else // mode VT52
  {
    if (lec(1, 0, ESC)) { return; }
    if (les(1, 0, CHR))
    {
      processToken(token_chr(), s[0], 0);
      resetTokenizer();
      return;
    }
    if (lec(2, 1, 'Y')) { return; }
    if (lec(3, 1, 'Y')) { return; }
    if (p < 4)
    {
      processToken(token_vt52(s[1]), 0, 0);
      resetTokenizer();
      return;
    }
    processToken(token_vt52(s[1]), s[2], s[3]);
    resetTokenizer();
  }
}

void Vt102Emulation::OSC_sequence_handler()
{
  int i, arg = 0;
  for (i = 2; i < m_tokenBufferPos && '0' <= m_tokenBuffer[i] && m_tokenBuffer[i] <= '9' ; i++)
  {
    arg = 10 * arg + (m_tokenBuffer[i] - '0');
  }
  if (m_tokenBuffer[i++] != ';')
  {
    reportDecodingError();
    return;
  }
  TQChar *str = new TQChar[m_tokenBufferPos - i - 1];
  for (int j = 0; j < m_tokenBufferPos - i - 1; j++)
  {
    str[j] = m_tokenBuffer[i + j];
  }
  TQString unistr(str, m_tokenBufferPos - i - 1);
  emit changeTitle(arg, unistr);
  delete [] str;
}

// Interpreting Codes ---------------------------------------------------------

/*
   Now that the incoming character stream is properly tokenized,
   meaning is assigned to them. These are either operations of
   the current screen or of the emulation class itself.

   The token to be interpreted comes in as a machine word
   possibly accompanied by two parameters.

   Likewise, the operations assigned to, come with up to two
   arguments. One could consider to make up a proper table
   from the function below.

   The technical reference manual provides more information
   about this mapping.
*/

void Vt102Emulation::processToken(int token, int p, int q)
{
  switch (token)
  {
    // Printable characters (32..255 but DEL (=127))
    case token_chr()    : m_currentScreen->displayCharacter(p);  break;

    // Control characters (0..31 but ESC (= 27), DEL)
    case token_ctl('@') : /* NUL: ignored */                         break;
    case token_ctl('A') : /* SOH: ignored */                         break;
    case token_ctl('B') : /* STX: ignored */                         break;
    case token_ctl('C') : /* ETX: ignored */                         break;
    case token_ctl('D') : /* EOT: ignored */                         break;
    case token_ctl('E') : reportAnswerBack();                        break;
    case token_ctl('F') : /* ACK: ignored */                         break;
    case token_ctl('G') : emit notifySessionState(NOTIFYBELL);       break;
    case token_ctl('H') : m_currentScreen->backSpace();              break;
    case token_ctl('I') : m_currentScreen->tab();                    break;
    case token_ctl('J') : m_currentScreen->newLine();                break;
    case token_ctl('K') : m_currentScreen->newLine();                break;
    case token_ctl('L') : m_currentScreen->newLine();                break;
    case token_ctl('M') : m_currentScreen->toStartOfLine();          break;
    case token_ctl('N') : useCharset(1);                             break;
    case token_ctl('O') : useCharset(0);                             break;
    case token_ctl('P') : /* DLE: ignored */                         break;
    case token_ctl('Q') : /* DC1: XON continue */                    break;
    case token_ctl('R') : /* DC2: ignored */                         break;
    case token_ctl('S') : /* DC3: XOFF halt*/                        break;
    case token_ctl('T') : /* DC4: ignored */                         break;
    case token_ctl('U') : /* NAK: ignored */                         break;
    case token_ctl('V') : /* SYN: ignored */                         break;
    case token_ctl('W') : /* ETB: ignored */                         break;
    case token_ctl('X') : m_currentScreen->displayCharacter(0x2592); break;
    case token_ctl('Y') : /* EM : ignored */                         break;
    case token_ctl('Z') : m_currentScreen->displayCharacter(0x2592); break;
    case token_ctl('[') : /* ESC: can't be here */                   break;
    case token_ctl('\\'): /* FS: ignored */                          break;
    case token_ctl(']') : /* GS: ignored */                          break;
    case token_ctl('^') : /* RS: ignored */                          break;
    case token_ctl('_') : /* US: ignored */                          break;

    // Escape codes of the form <ESC><CHR but '[]()+*%#'>
    case token_esc('D') : m_currentScreen->index();                  break;
    case token_esc('E') : m_currentScreen->nextLine();               break;
    case token_esc('H') : m_currentScreen->changeTabStop(true);      break;
    case token_esc('M') : m_currentScreen->reverseIndex();           break;
    case token_esc('Z') : reportTerminalType();                      break;
    case token_esc('c') : reset();                                   break;
    case token_esc('n') : useCharset(2);                             break;
    case token_esc('o') : useCharset(3);                             break;
    case token_esc('7') : saveCursor();                              break;
    case token_esc('8') : restoreCursor();                           break;
    case token_esc('=') : setMode(MODE_AppKeyPad);                   break;
    case token_esc('>') : resetMode(MODE_AppKeyPad);                 break;
    case token_esc('<') : setMode(MODE_Ansi);                        break;

    // Escape codes of the form <ESC><any of '()+*%'> C
    case token_esc_cs('(', '0') : setCharset(0, '0');    break;
    case token_esc_cs('(', 'A') : setCharset(0, 'A');    break;
    case token_esc_cs('(', 'B') : setCharset(0, 'B');    break;
    case token_esc_cs(')', '0') : setCharset(1, '0');    break;
    case token_esc_cs(')', 'A') : setCharset(1, 'A');    break;
    case token_esc_cs(')', 'B') : setCharset(1, 'B');    break;
    case token_esc_cs('*', '0') : setCharset(2, '0');    break;
    case token_esc_cs('*', 'A') : setCharset(2, 'A');    break;
    case token_esc_cs('*', 'B') : setCharset(2, 'B');    break;
    case token_esc_cs('+', '0') : setCharset(3, '0');    break;
    case token_esc_cs('+', 'A') : setCharset(3, 'A');    break;
    case token_esc_cs('+', 'B') : setCharset(3, 'B');    break;
    case token_esc_cs('%', 'G') : setCodec(Utf8Codec);   break;
    case token_esc_cs('%', '@') : setCodec(LocaleCodec); break;

    // Escape codes of the form <ESC>'#' C
    case token_esc_de('3') : /* Ignored: double high, top half     */            break;
    case token_esc_de('4') : /* Ignored: double high, bottom half  */            break;
    case token_esc_de('5') : /* Ignored: single width, single high */            break;
    case token_esc_de('6') : /* Ignored: double width, single high */            break;
    case token_esc_de('8') : m_currentScreen->helpAlign();                       break;

    case token_csi_ps('K',   0) : m_currentScreen->clearToEndOfLine();           break;
    case token_csi_ps('K',   1) : m_currentScreen->clearToBeginOfLine();         break;
    case token_csi_ps('K',   2) : m_currentScreen->clearEntireLine();            break;
    case token_csi_ps('J',   0) : m_currentScreen->clearToEndOfScreen();         break;
    case token_csi_ps('J',   1) : m_currentScreen->clearToBeginOfScreen();       break;
    case token_csi_ps('J',   2) : m_currentScreen->clearEntireScreen();          break;
    case token_csi_ps('J',   3) : clearHistory();                                break;
    case token_csi_ps('g',   0) : m_currentScreen->changeTabStop(false);         break;
    case token_csi_ps('g',   3) : m_currentScreen->clearTabStops();              break;
    case token_csi_ps('h',   4) : m_currentScreen->setMode(MODE_Insert);         break;
    case token_csi_ps('h',  20) : setMode(MODE_NewLine);                         break;
    case token_csi_ps('i',   0) : /* Ignored: attached printer */                break;
    case token_csi_ps('l',   4) : m_currentScreen->resetMode(MODE_Insert);       break;
    case token_csi_ps('l',  20) : resetMode(MODE_NewLine);                       break;

    case token_csi_ps('m',   0) : m_currentScreen->setDefaultRendition();        break;
    case token_csi_ps('m',   1) : m_currentScreen->setRendition(RE_BOLD);        break;
    case token_csi_ps('m',   4) : m_currentScreen->setRendition(RE_UNDERLINE);   break;
    case token_csi_ps('m',   5) : m_currentScreen->setRendition(RE_BLINK);       break;
    case token_csi_ps('m',   7) : m_currentScreen->setRendition(RE_REVERSE);     break;
    case token_csi_ps('m',  10) : /* Ignored: mapping related */                 break;
    case token_csi_ps('m',  11) : /* Ignored: mapping related */                 break;
    case token_csi_ps('m',  12) : /* Ignored: mapping related */                 break;
    case token_csi_ps('m',  22) : m_currentScreen->resetRendition(RE_BOLD);      break;
    case token_csi_ps('m',  24) : m_currentScreen->resetRendition(RE_UNDERLINE); break;
    case token_csi_ps('m',  25) : m_currentScreen->resetRendition(RE_BLINK);     break;
    case token_csi_ps('m',  27) : m_currentScreen->resetRendition(RE_REVERSE);   break;

    case token_csi_ps('m',  30) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 0);  break;
    case token_csi_ps('m',  31) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 1);  break;
    case token_csi_ps('m',  32) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 2);  break;
    case token_csi_ps('m',  33) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 3);  break;
    case token_csi_ps('m',  34) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 4);  break;
    case token_csi_ps('m',  35) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 5);  break;
    case token_csi_ps('m',  36) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 6);  break;
    case token_csi_ps('m',  37) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 7);  break;

    case token_csi_ps('m',  38) : m_currentScreen->setForeColor(p, q);                   break;
    case token_csi_ps('m',  39) : m_currentScreen->setForeColor(COLOR_SPACE_DEFAULT, 0); break;

    case token_csi_ps('m',  40) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 0);  break;
    case token_csi_ps('m',  41) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 1);  break;
    case token_csi_ps('m',  42) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 2);  break;
    case token_csi_ps('m',  43) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 3);  break;
    case token_csi_ps('m',  44) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 4);  break;
    case token_csi_ps('m',  45) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 5);  break;
    case token_csi_ps('m',  46) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 6);  break;
    case token_csi_ps('m',  47) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 7);  break;

    case token_csi_ps('m',  48) : m_currentScreen->setBackColor(p, q);                   break;
    case token_csi_ps('m',  49) : m_currentScreen->setBackColor(COLOR_SPACE_DEFAULT, 1); break;

    case token_csi_ps('m',  58) : m_currentScreen->setULColor(p, q);                     break;
    case token_csi_ps('m',  59) : m_currentScreen->setULColor(COLOR_SPACE_UNDEFINED, 0); break;

    case token_csi_ps('m',  90) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM,  8); break;
    case token_csi_ps('m',  91) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM,  9); break;
    case token_csi_ps('m',  92) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 10); break;
    case token_csi_ps('m',  93) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 11); break;
    case token_csi_ps('m',  94) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 12); break;
    case token_csi_ps('m',  95) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 13); break;
    case token_csi_ps('m',  96) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 14); break;
    case token_csi_ps('m',  97) : m_currentScreen->setForeColor(COLOR_SPACE_SYSTEM, 15); break;

    case token_csi_ps('m', 100) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM,  8); break;
    case token_csi_ps('m', 101) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM,  9); break;
    case token_csi_ps('m', 102) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 10); break;
    case token_csi_ps('m', 103) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 11); break;
    case token_csi_ps('m', 104) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 12); break;
    case token_csi_ps('m', 105) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 13); break;
    case token_csi_ps('m', 106) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 14); break;
    case token_csi_ps('m', 107) : m_currentScreen->setBackColor(COLOR_SPACE_SYSTEM, 15); break;

    case token_csi_ps('n',   5) : reportStatus();             break;
    case token_csi_ps('n',   6) : reportCursorPosition();     break;
    case token_csi_ps('q',   0) : /* Ignored: LEDs off */     break;
    case token_csi_ps('q',   1) : /* Ignored: LED1 on  */     break;
    case token_csi_ps('q',   2) : /* Ignored: LED2 on  */     break;
    case token_csi_ps('q',   3) : /* Ignored: LED3 on  */     break;
    case token_csi_ps('q',   4) : /* Ignored: LED4 on  */     break;
    case token_csi_ps('s',   0) : saveCursor();               break;
    case token_csi_ps('t',   8) : emit changeImageSize(q, p); break;

    // TDE extenstion: change tab text color : \e[28;<color>t  color: from 0 to 16777215
    case token_csi_ps('t',  28) : emit changeTabTextColor(p); break;

    case token_csi_ps('u',   0) : restoreCursor();            break;
    case token_csi_ps('x',   0) : reportTerminalParms(2);     break;
    case token_csi_ps('x',   1) : reportTerminalParms(3);     break;

    // Escape codes of the form <ESC>'[' {Pn} ';' {Pn} C
    case token_csi_pn('@') : m_currentScreen->insertChars(p);     break;
    case token_csi_pn('A') : m_currentScreen->cursorUp(p);        break;
    case token_csi_pn('B') : m_currentScreen->cursorDown(p);      break;
    case token_csi_pn('C') : m_currentScreen->cursorRight(p);     break;
    case token_csi_pn('D') : m_currentScreen->cursorLeft(p);      break;
    case token_csi_pn('E') : m_currentScreen->cursorNextLine(p);  break;
    case token_csi_pn('F') : m_currentScreen->cursorPrevLine(p);  break;
    case token_csi_pn('G') : m_currentScreen->setCursorX(p);      break;
    case token_csi_pn('H') : m_currentScreen->setCursorYX(p, q);  break;
    case token_csi_pn('I') : m_currentScreen->tab(p);             break;
    case token_csi_pn('L') : m_currentScreen->insertLines(p);     break;
    case token_csi_pn('M') : m_currentScreen->deleteLines(p);     break;
    case token_csi_pn('P') : m_currentScreen->deleteChars(p);     break;
    case token_csi_pn('S') : m_currentScreen->scrollUp(p);        break;
    case token_csi_pn('T') : m_currentScreen->scrollDown(p);      break;
    case token_csi_pn('X') : m_currentScreen->eraseChars(p);      break;
    case token_csi_pn('Z') : m_currentScreen->backTab(p);         break;
    case token_csi_pn('b') : m_currentScreen->repeatChars(p);     break;
    case token_csi_pn('c') : reportTerminalType();                break;
    case token_csi_pn('d') : m_currentScreen->setCursorY(p);      break;
    case token_csi_pn('f') : m_currentScreen->setCursorYX(p, q);  break;
    case token_csi_pn('r') : setMargins(p, q);                    break;
    case token_csi_pn('y') : /* Ignored: confidence test */       break;

    // Escape codes of the form <ESC>'[' '?' {Pn} ';' ...  C
    case token_csi_pr('h',    1) : setMode(MODE_AppCuKeys);       break;
    case token_csi_pr('l',    1) : resetMode(MODE_AppCuKeys);     break;
    case token_csi_pr('s',    1) : saveMode(MODE_AppCuKeys);      break;
    case token_csi_pr('r',    1) : restoreMode(MODE_AppCuKeys);   break;

    case token_csi_pr('l',    2) : resetMode(MODE_Ansi);          break;

    case token_csi_pr('h',    3) : setMode(MODE_132Columns);      break;
    case token_csi_pr('l',    3) : resetMode(MODE_132Columns);    break;

    case token_csi_pr('h',    4) : /* Ignored: soft scrolling */  break;
    case token_csi_pr('l',    4) : /* Ignored: soft scrolling */  break;

    case token_csi_pr('h',    5) : m_currentScreen->setMode(MODE_Screen);     break;
    case token_csi_pr('l',    5) : m_currentScreen->resetMode(MODE_Screen);   break;

    case token_csi_pr('h',    6) : m_currentScreen->setMode(MODE_Origin);     break;
    case token_csi_pr('l',    6) : m_currentScreen->resetMode(MODE_Origin);   break;
    case token_csi_pr('s',    6) : m_currentScreen->saveMode(MODE_Origin);    break;
    case token_csi_pr('r',    6) : m_currentScreen->restoreMode(MODE_Origin); break;

    case token_csi_pr('h',    7) : m_currentScreen->setMode(MODE_Wrap);       break;
    case token_csi_pr('l',    7) : m_currentScreen->resetMode(MODE_Wrap);     break;
    case token_csi_pr('s',    7) : m_currentScreen->saveMode(MODE_Wrap);      break;
    case token_csi_pr('r',    7) : m_currentScreen->restoreMode(MODE_Wrap);   break;

    case token_csi_pr('h',    8) : /* Ignored: autorepeat on  */    break;
    case token_csi_pr('l',    8) : /* Ignored: autorepeat off */    break;
    case token_csi_pr('s',    8) : /* Ignored: autorepeat on  */    break;
    case token_csi_pr('r',    8) : /* Ignored: autorepeat off */    break;

    case token_csi_pr('h',    9) : /* Ignored: interlace */         break;
    case token_csi_pr('l',    9) : /* Ignored: interlace */         break;
    case token_csi_pr('s',    9) : /* Ignored: interlace */         break;
    case token_csi_pr('r',    9) : /* Ignored: interlace */         break;

    case token_csi_pr('h',   12) : /* Ignored: Cursor blink */      break;
    case token_csi_pr('l',   12) : /* Ignored: Cursor blink */      break;
    case token_csi_pr('s',   12) : /* Ignored: Cursor blink */      break;
    case token_csi_pr('r',   12) : /* Ignored: Cursor blink */      break;

    case token_csi_pr('h',   25) : setMode(MODE_Cursor);            break;
    case token_csi_pr('l',   25) : resetMode(MODE_Cursor);          break;
    case token_csi_pr('s',   25) : saveMode(MODE_Cursor);           break;
    case token_csi_pr('r',   25) : restoreMode(MODE_Cursor);        break;

    case token_csi_pr('h',   40) : setMode(MODE_Allow132Columns);   break;
    case token_csi_pr('l',   40) : resetMode(MODE_Allow132Columns); break;

    case token_csi_pr('h',   41) : /* Ignored: obsolete fix */      break;
    case token_csi_pr('l',   41) : /* Ignored: obsolete fix */      break;
    case token_csi_pr('s',   41) : /* Ignored: obsolete fix */      break;
    case token_csi_pr('r',   41) : /* Ignored: obsolete fix */      break;

    case token_csi_pr('h',   47) : setMode(MODE_AppScreen);         break;
    case token_csi_pr('l',   47) : resetMode(MODE_AppScreen);       break;
    case token_csi_pr('s',   47) : saveMode(MODE_AppScreen);        break;
    case token_csi_pr('r',   47) : restoreMode(MODE_AppScreen);     break;

    case token_csi_pr('h',   67) : /* Ignored: DECBKM */            break;
    case token_csi_pr('l',   67) : /* Ignored: DECBKM */            break;
    case token_csi_pr('s',   67) : /* Ignored: DECBKM */            break;
    case token_csi_pr('r',   67) : /* Ignored: DECBKM */            break;

    // XTerm defines the following modes:
    // SET_VT200_MOUSE             1000
    // SET_VT200_HIGHLIGHT_MOUSE   1001
    // SET_BTN_EVENT_MOUSE         1002
    // SET_ANY_EVENT_MOUSE         1003
    //
    // FIXME: Modes 1000,1002 and 1003 have subtle differences which we don't
    // support yet, we treat them all the same.

    case token_csi_pr('h', 1000) : setMode(MODE_Mouse1000);       break;
    case token_csi_pr('l', 1000) : resetMode(MODE_Mouse1000);     break;
    case token_csi_pr('s', 1000) : saveMode(MODE_Mouse1000);      break;
    case token_csi_pr('r', 1000) : restoreMode(MODE_Mouse1000);   break;

    case token_csi_pr('h', 1001) : /* Ignored: mouse tracking */  break;
    case token_csi_pr('l', 1001) : resetMode(MODE_Mouse1000);     break;
    case token_csi_pr('s', 1001) : /* Ignored: mouse tracking */  break;
    case token_csi_pr('r', 1001) : /* Ignored: mouse tracking */  break;

    case token_csi_pr('h', 1002) : setMode(MODE_Mouse1000);       break;
    case token_csi_pr('l', 1002) : resetMode(MODE_Mouse1000);     break;
    case token_csi_pr('s', 1002) : saveMode(MODE_Mouse1000);      break;
    case token_csi_pr('r', 1002) : restoreMode(MODE_Mouse1000);   break;

    case token_csi_pr('h', 1003) : setMode(MODE_Mouse1000);       break;
    case token_csi_pr('l', 1003) : resetMode(MODE_Mouse1000);     break;
    case token_csi_pr('s', 1003) : saveMode(MODE_Mouse1000);      break;
    case token_csi_pr('r', 1003) : restoreMode(MODE_Mouse1000);   break;

    case token_csi_pr('h', 1006) : setMode(MODE_Mouse1006);       break;
    case token_csi_pr('l', 1006) : resetMode(MODE_Mouse1006);     break;
    case token_csi_pr('s', 1006) : saveMode(MODE_Mouse1006);      break;
    case token_csi_pr('r', 1006) : restoreMode(MODE_Mouse1006);   break;

    case token_csi_pr('h', 1047) : setMode(MODE_AppScreen);       break;
    case token_csi_pr('l', 1047) :
      m_screen[1]->clearEntireScreen();
      resetMode(MODE_AppScreen);
      break;
    case token_csi_pr('s', 1047) : saveMode(MODE_AppScreen);      break;
    case token_csi_pr('r', 1047) : restoreMode(MODE_AppScreen);   break;

    case token_csi_pr('h', 1048) : saveCursor();                  break;
    case token_csi_pr('l', 1048) : restoreCursor();               break;
    case token_csi_pr('s', 1048) : saveCursor();                  break;
    case token_csi_pr('r', 1048) : restoreCursor();               break;

    case token_csi_pr('h', 1049) :
      saveCursor();
      m_screen[1]->clearEntireScreen();
      setMode(MODE_AppScreen);
      break;
    case token_csi_pr('l', 1049) :
      resetMode(MODE_AppScreen);
      restoreCursor();
      break;

    case token_csi_pr('h', 2004) : setMode(MODE_BracketedPaste);     break;
    case token_csi_pr('l', 2004) : resetMode(MODE_BracketedPaste);   break;
    case token_csi_pr('s', 2004) : saveMode(MODE_BracketedPaste);    break;
    case token_csi_pr('r', 2004) : restoreMode(MODE_BracketedPaste); break;

    // Escape codes of the form <ESC>'[' '>' {Pn} ';' ...  C
    case token_csi_pg('c') : reportSecondaryAttributes();            break;

    // Escape codes of the form <ESC>'[' '!' {Pn} ';' ...  C
    case token_csi_pe('p') : /* Ignored: reset() */                  break;

    // VT52 escape codes
    case token_vt52('A') : m_currentScreen->cursorUp(1);             break;
    case token_vt52('B') : m_currentScreen->cursorDown(1);           break;
    case token_vt52('C') : m_currentScreen->cursorRight(1);          break;
    case token_vt52('D') : m_currentScreen->cursorLeft(1);           break;

    case token_vt52('F') : setAndUseCharset(0, '0');                 break;
    case token_vt52('G') : setAndUseCharset(0, 'B');                 break;

    case token_vt52('H') : m_currentScreen->setCursorYX(1, 1);       break;
    case token_vt52('I') : m_currentScreen->reverseIndex();          break;
    case token_vt52('J') : m_currentScreen->clearToEndOfScreen();    break;
    case token_vt52('K') : m_currentScreen->clearToEndOfLine();      break;
    case token_vt52('Y') : m_currentScreen->setCursorYX(p-31, q-31); break;
    case token_vt52('Z') : reportTerminalType();                     break;
    case token_vt52('<') : setMode(MODE_Ansi);                       break;
    case token_vt52('=') : setMode(MODE_AppKeyPad);                  break;
    case token_vt52('>') : resetMode(MODE_AppKeyPad);                break;

    default : reportDecodingError(); break;
  };
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                          Terminal to Host protocol                        */
/*                                                                           */
/* ------------------------------------------------------------------------- */

/*
   Outgoing bytes originate from several sources:

   - Replies to Enquiries
   - Mouse Events
   - Keyboard Events
*/

void Vt102Emulation::sendString(const char *s)
{
  emit sendData(s, strlen(s));
}

void Vt102Emulation::reportCursorPosition()
{
  char tmp[20];
  sprintf(tmp, "\033[%d;%dR", m_currentScreen->getCursorY()+1, m_currentScreen->getCursorX()+1);
  sendString(tmp);
}

void Vt102Emulation::reportTerminalType()
{
  // Primary device attribute response (Request was: ^[[0c or ^[[c (from TT321 Users Guide))
  //   VT220:  ^[[?63;1;2;3;6;7;8c   (list deps on emul. capabilities)
  //   VT100:  ^[[?1;2c
  //   VT101:  ^[[?1;0c
  //   VT102:  ^[[?6v
  if (getMode(MODE_Ansi))
  {
    sendString("\033[?1;2c");     // I'm a VT100
  }
  else
  {
    sendString("\033/Z");         // I'm a VT52
  }
}

void Vt102Emulation::reportSecondaryAttributes()
{
  // Seconday device attribute response (Request was: ^[[>0c or ^[[>c)
  if (getMode(MODE_Ansi))
  {
    sendString("\033[>0;115;0c"); // Why 115?  ;)
  }
  else
  {
    sendString("\033/Z");  // FIXME I don't think VT52 knows about it but kept for
                          // konsoles backward compatibility.
  }
}

void Vt102Emulation::reportTerminalParms(int p)
{
  char tmp[100];
  sprintf(tmp, "\033[%d;1;1;112;112;1;0x", p); // not really true.
  sendString(tmp);
}

void Vt102Emulation::clearScreenAndSetColumns(int columnCount)
{
  emit changeColumns(columnCount);
  clearEntireScreen();
  setDefaultMargins();
  m_currentScreen->setCursorYX(0, 0);
}

void Vt102Emulation::reportStatus()
{
  sendString("\033[0n"); //VT100. Device status report. 0 = Ready.
}

void Vt102Emulation::reportAnswerBack()
{
  sendString(""); // This is really obsolete VT100 stuff.
}

void Vt102Emulation::sendMouseEvent(int buttons, int column, int line, int eventType)
{
  char tmp[64];
  if (!m_connected || column < 1 || line < 1)
  {
    return;
  }
  if (getMode(MODE_Mouse1006))
  {
    sprintf(tmp, "\033[<%d;%d;%d%c", buttons, column, line, eventType == 2 ? 'm' : 'M');
  }
  else
  {
    if (eventType == 2)
    {
      buttons = (buttons & ~3) | 3;
    }
    sprintf(tmp, "\033[M%c%c%c", buttons + 0x20, column + 0x20, line + 0x20);
  }
  sendString(tmp);
}

void Vt102Emulation::scrollLock(const bool lock)
{
  m_scrollLock = lock;
  emit lockPty(lock);
#if defined(HAVE_XKB)
  if (m_scrollLock)
  {
    scrolllock_set_on();
  }
  else
  {
    scrolllock_set_off();
  }
#endif
}

#define encodeMode(M, B) BITS(B, getMode(M))
#define encodeStat(M, B) BITS(B, ((ev->state() & (M)) == (M)))

/*
   Keyboard event handling has been simplified somewhat by pushing
   the complications towards a configuration file [see KeyTrans class].
*/

void Vt102Emulation::onKeyPress(TQKeyEvent *ev)
{
  if (!m_listenToKeyPress) return; // someone else gets the keys

  emit notifySessionState(NOTIFYNORMAL);

  // lookup in keyboard translation table ...
  int cmd = CMD_none;
  const char *txt;
  int len;
  bool metaspecified;
  int bits = encodeMode(MODE_NewLine      , BITS_NewLine  ) + // OLD,
             encodeMode(MODE_Ansi         , BITS_Ansi     ) + // OBSOLETE,
             encodeMode(MODE_AppCuKeys    , BITS_AppCuKeys) + // VT100 stuff
             encodeMode(MODE_AppScreen    , BITS_AppScreen) + // VT100 stuff
             encodeStat(TQt::ControlButton, BITS_Control  ) +
             encodeStat(TQt::ShiftButton  , BITS_Shift    ) +
             encodeStat(TQt::AltButton    , BITS_Alt      );
  if (m_metaKeyMode)
  {
    bits += encodeStat(TQt::MetaButton , BITS_Alt);
  }
  m_keyTranslator->findEntry(ev->key(), bits, &cmd, &txt, &len, &metaspecified);
  if (m_connected)
  {
    switch(cmd) // ... and execute if found.
    {
      case CMD_scrollPageUp   : m_gui->doScroll(-m_gui->lines()/2); return;
      case CMD_scrollPageDown : m_gui->doScroll(+m_gui->lines()/2); return;
      case CMD_scrollLineUp   : m_gui->doScroll(-1);                return;
      case CMD_scrollLineDown : m_gui->doScroll(+1);                return;
      case CMD_scrollLock     : toggleScrollLock();                 return;
    }
  }
  if (m_scrollLock)
  {
    switch(ev->key())
    {
      case TQt::Key_Down     : m_gui->doScroll(+1); return;
      case TQt::Key_Up       : m_gui->doScroll(-1); return;
      case TQt::Key_PageUp   : m_gui->doScroll(-m_gui->lines()/2); return;
      case TQt::Key_PageDown : m_gui->doScroll( m_gui->lines()/2); return;
    }
  }

  // revert to non-history when typing
  if (m_currentScreen->getHistCursor() != m_currentScreen->getHistLines() &&
      (!ev->text().isEmpty() || ev->key()==TQt::Key_Down || ev->key()==TQt::Key_Up ||
       ev->key()==TQt::Key_Left || ev->key()==TQt::Key_Right || ev->key()==TQt::Key_PageUp ||
       ev->key()==TQt::Key_PageDown))
  {
    m_currentScreen->setHistCursor(m_currentScreen->getHistLines());
  }

  if (cmd==CMD_send)
  {
    bool escPrefix = (ev->state() & TQt::AltButton) ||
        (m_metaKeyMode && (ev->state() & TQt::MetaButton) && !metaspecified);
    TQByteArray seq;
    seq.resize(escPrefix ? len + 1 : len);
    char *p = seq.data();
    if (escPrefix)
    {
      *p++ = '\033'; // ESC, this is the ALT prefix
    }
    for (int i = 0; i < len; i++)
    {
      *p++ = txt[i];
    }
    emit sendData(seq.data(), seq.size());
    return;
  }

  // fall back handling
  // Note that Ctrl+@ (the NUL byte) produces no text at all from XLookupString, so
  // it is included in the fallback handling even though ev->text() is empty.
  if (!ev->text().isEmpty() ||
      ((ev->state() & TQt::ControlButton) && ev->key() == TQt::Key_At))
  {
    bool escPrefix = (ev->state() & TQt::AltButton) ||
        (m_metaKeyMode && (ev->state() & TQt::MetaButton));
    TQCString tmpText = m_codec->fromUnicode(ev->text());   // encode for application
    // In case of the NUL byte (Ctrl+@), the text is empty,
    // so we need to recover the byte from ev->ascii().
    int tmpLen = tmpText.length() > 0 ? (int)tmpText.length() : 1;
    TQByteArray seq;
    seq.resize(escPrefix ? tmpLen + 1 : tmpLen);
    char *p = seq.data();
    if (escPrefix)
    {
      *p++ = '\033'; // ESC, this is the ALT prefix
    }
    if (tmpText.length() > 0)
    {
      for (uint i = 0; i < tmpText.length(); i++)
      {
        *p++ = tmpText[i];
      }
    }
    else
    {
      *p++ = ev->ascii(); // NUL byte, e.g. Ctrl+@
    }
    emit sendData(seq.data(), seq.size());
    return;
  }
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                VT100 Charsets                             */
/*                                                                           */
/* ------------------------------------------------------------------------- */

// Character Set Conversion ------------------------------------------------ --

/*
   The processing contains a VT100 specific code translation layer.
   It's still in use and mainly responsible for the line drawing graphics.

   These and some other glyphs are assigned to codes (0x5f-0xfe)
   normally occupied by the latin letters. Since this codes also
   appear within control sequences, the extra code conversion
   does not permute with the tokenizer and is placed behind it
   in the pipeline. It only applies to tokens, which represent
   plain characters.

   This conversion it eventually continued in TerminalDisplay.cpp, since
   it might involve VT100 enhanced fonts, which have these
   particular glyphs allocated in (0x00-0x1f) in their code page.
*/

#define CHARSET m_charset[m_currentScreen == m_screen[1]]

// Apply current character map.

unsigned short Vt102Emulation::applyCharset(unsigned short c)
{
  if (CHARSET.graphic && 0x5f <= c && c <= 0x7e)
  {
    return vt100_graphics[c-0x5f];
  }
  if (CHARSET.pound && c == '#')
  {
    return 0xa3; //This mode is obsolete
  }
  return c;
}

void Vt102Emulation::resetCharset(int scrno)
{
  m_charset[scrno].cu_cs   = 0;
  strncpy(m_charset[scrno].charset, "BBBB", 4);
  m_charset[scrno].sa_graphic = false;
  m_charset[scrno].sa_pound   = false;
  m_charset[scrno].graphic = false;
  m_charset[scrno].pound   = false;
}

void Vt102Emulation::setCharset(int n, int cs)
{
  m_charset[0].charset[n&3] = cs;
  useCharset(m_charset[0].cu_cs);

  m_charset[1].charset[n&3] = cs;
  useCharset(m_charset[1].cu_cs);
}

void Vt102Emulation::setAndUseCharset(int n, int cs)
{
  CHARSET.charset[n&3] = cs;
  useCharset(n&3);
}

void Vt102Emulation::useCharset(int n)
{
  CHARSET.cu_cs   = n&3;
  CHARSET.graphic = (CHARSET.charset[n&3] == '0');
  CHARSET.pound   = (CHARSET.charset[n&3] == 'A'); //This mode is obsolete
}

void Vt102Emulation::setMargins(int top, int bot)
{
  m_screen[0]->setMargins(top, bot);
  m_screen[1]->setMargins(top, bot);
}

void Vt102Emulation::setDefaultMargins()
{
  m_screen[0]->setDefaultMargins();
  m_screen[1]->setDefaultMargins();
}

void Vt102Emulation::saveCursor()
{
  CHARSET.sa_graphic = CHARSET.graphic;
  CHARSET.sa_pound   = CHARSET.pound; //This mode is obsolete
  m_currentScreen->saveCursor();
}

void Vt102Emulation::restoreCursor()
{
  CHARSET.graphic = CHARSET.sa_graphic;
  CHARSET.pound   = CHARSET.sa_pound; //This mode is obsolete
  m_currentScreen->restoreCursor();
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                Mode Operations                            */
/*                                                                           */
/* ------------------------------------------------------------------------- */

void Vt102Emulation::resetModes()
{
  // MODE_Allow132Columns is not reset here
  // to match XTerm's behaviour (see XTerm's VTReset() function)

  resetMode(MODE_Mouse1000);
  saveMode(MODE_Mouse1000);

  resetMode(MODE_Mouse1006);
  saveMode(MODE_Mouse1006);

  resetMode(MODE_BracketedPaste);
  saveMode(MODE_BracketedPaste);

  resetMode(MODE_132Columns);
  saveMode(MODE_132Columns);

  resetMode(MODE_AppScreen);
  saveMode(MODE_AppScreen);

  resetMode(MODE_AppCuKeys);
  saveMode(MODE_AppCuKeys);

  resetMode(MODE_NewLine);
  setMode(MODE_Ansi);

  m_scrollLock = false;
}

void Vt102Emulation::setMode(int m)
{
  m_currentModes.mode[m] = true;
  switch (m)
  {
    case MODE_132Columns:
      if (getMode(MODE_Allow132Columns))
        clearScreenAndSetColumns(132);
      else
        m_currentModes.mode[m] = false;
      break;

    case MODE_Mouse1000:
    case MODE_Mouse1006:
      if (m_connected)
      {
        m_gui->setUsesMouseTracking(false);
      }
      break;

    case MODE_BracketedPaste:
      emit programBracketedPasteModeChanged(true);
      break;

    case MODE_AppScreen:
      m_screen[1]->clearSelection();
      setScreen(1);
      break;
  }
  if (m < MODES_SCREEN || m == MODE_NewLine)
  {
    m_screen[0]->setMode(m);
    m_screen[1]->setMode(m);
  }
}

void Vt102Emulation::resetMode(int m)
{
  m_currentModes.mode[m] = false;
  switch (m)
  {
    case MODE_132Columns:
      if (getMode(MODE_Allow132Columns))
        clearScreenAndSetColumns(80);
      break;

    case MODE_Mouse1000:
    case MODE_Mouse1006:
      if (m_connected)
      {
        m_gui->setUsesMouseTracking(!(getMode(MODE_Mouse1000) || getMode(MODE_Mouse1006)));
      }
      break;

    case MODE_BracketedPaste:
      emit programBracketedPasteModeChanged(false);
      break;

    case MODE_AppScreen:
      m_screen[0]->clearSelection();
      setScreen(0);
      break;
  }
  if (m < MODES_SCREEN || m == MODE_NewLine)
  {
    m_screen[0]->resetMode(m);
    m_screen[1]->resetMode(m);
  }
}

void Vt102Emulation::restoreMode(int m)
{
  if (m_savedModes.mode[m])
  {
    setMode(m);
  }
  else
  {
    resetMode(m);
  }
}

void Vt102Emulation::setConnect(bool c)
{
  Emulation::setConnect(c);
  if (m_gui)
  {
    TQObject::disconnect(m_gui, TQ_SIGNAL(sendStringToEmu(const char*)),
                        this, TQ_SLOT(sendString(const char*)));
  }
  if (c)
  {
    // refresh mouse mode
    if (getMode(MODE_Mouse1000))
    {
      setMode(MODE_Mouse1000);
    }
    else
    {
      resetMode(MODE_Mouse1000);
    }
    if (getMode(MODE_Mouse1006))
    {
      setMode(MODE_Mouse1006);
    }
    else
    {
      resetMode(MODE_Mouse1006);
    }
#if defined(HAVE_XKB)
    if (m_scrollLock)
    {
      scrolllock_set_on();
    }
    else
    {
      scrolllock_set_off();
    }
#endif
    TQObject::connect(m_gui, TQ_SIGNAL(sendStringToEmu(const char*)),
                     this, TQ_SLOT(sendString(const char*)));
  }
}

char Vt102Emulation::eraseChar() const
{
  int cmd = CMD_none;
  const char *txt;
  int len;
  bool metaspecified;

  if (m_keyTranslator->findEntry(TQt::Key_Backspace, 0, &cmd, &txt, &len,
      &metaspecified) && (cmd==CMD_send) && (len == 1))
  {
    return txt[0];
  }
  return '\b';
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                               Diagnostic                                  */
/*                                                                           */
/* ------------------------------------------------------------------------- */

/*! shows the contents of the scan buffer.
    This functions is used for diagnostics. It is called by \e reportDecodingError
    to inform about strings that cannot be decoded or handled by the emulation.
    \sa reportDecodingError
*/
static void hexdump(int *s, int len)
{
  int i;
  for (i = 0; i < len; i++)
  {
    if (s[i] == '\\')
      printf("\\\\");
    else
    if ((s[i]) > 32 && s[i] < 127)
      printf("%c", s[i]);
    else
      printf("\\%04x(hex)", s[i]);
  }
}

void Vt102Emulation::reportDecodingError()
{
#ifndef NDEBUG
  printf("[konsole Vt102Emulation] Undecodable/unrecognized.\n");
  if (m_tokenBufferPos == 0 || (m_tokenBufferPos == 1 && (m_tokenBuffer[0] & 0xff) >= 32))
  {
    return;
  }
  printf("token: "); hexdump(m_tokenBuffer, m_tokenBufferPos); printf("\n");
#endif
}

}

/****************************************************************************
 Originally comes from NumLockX http://dforce.sh.cvut.cz/~seli/en/numlockx

 NumLockX

 Copyright (C) 2000-2001 Lubos Lunak        <l.lunak@kde.org>
 Copyright (C) 2001      Oswald Buddenhagen <ossi@kde.org>

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.
****************************************************************************/

#if defined(HAVE_XKB)

#include <X11/Xlib.h>

#define explicit myexplicit
#include <X11/XKBlib.h>
#undef explicit

#include <X11/keysym.h>

/* the XKB stuff is based on code created by Oswald Buddenhagen <ossi@kde.org> */
static int xkb_init()
{
    int xkb_opcode, xkb_event, xkb_error;
    int xkb_lmaj = XkbMajorVersion;
    int xkb_lmin = XkbMinorVersion;
    return XkbLibraryVersion(&xkb_lmaj, &xkb_lmin)
        && XkbQueryExtension(tqt_xdisplay(), &xkb_opcode, &xkb_event, &xkb_error,
             &xkb_lmaj, &xkb_lmin);
}

static unsigned int xkb_scrolllock_mask()
{
  int scrolllock_mask = 0;
  XModifierKeymap *map = XGetModifierMapping(tqt_xdisplay());
  KeyCode scrolllock_keycode = XKeysymToKeycode(tqt_xdisplay(), XK_Scroll_Lock);
  if (scrolllock_keycode == NoSymbol)
  {
    XFreeModifiermap(map);
    return 0;
  }
  for (int i = 0; i < 8; ++i)
  {
    if (map->modifiermap[ map->max_keypermod * i ] == scrolllock_keycode)
    {
      scrolllock_mask += 1 << i;
    }
  }

  XFreeModifiermap(map);
  return scrolllock_mask;
}


static unsigned int scrolllock_mask = 0;

static void scrolllock_set_on()
{
    if (!scrolllock_mask)
    {
       if (!xkb_init())
       {
         return;
       }
       scrolllock_mask = xkb_scrolllock_mask();
       if (scrolllock_mask == 0)
       {
         return;
       }
    }
    XkbLockModifiers(tqt_xdisplay(), XkbUseCoreKbd, scrolllock_mask, scrolllock_mask);
}

static void scrolllock_set_off()
{
    if (!scrolllock_mask)
    {
       if (!xkb_init())
       {
         return;
       }
       scrolllock_mask = xkb_scrolllock_mask();
       if (scrolllock_mask == 0)
       {
         return;
       }
    }
    XkbLockModifiers(tqt_xdisplay(), XkbUseCoreKbd, scrolllock_mask, 0);
}
#endif // defined(HAVE_XKB)

#include "Vt102Emulation.moc"
