/*
    This program is free software; you can redistribute it and/or
    modify it under the terms of the GNU General Public License
    as published by the Free Software Foundation; either version 2
    of the License, or (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program; if not, write to the Free Software
    Foundation, Inc., 51 Franklin Street, Fifth Floor,
    Boston, MA  02110-1301, USA.

    ---
    Copyright (C) 2005, Anders Lund <anders@alweb.dk>
 */

#ifndef _KateSessionMenu_h_
#define _KateSessionMenu_h_

#include <kpanelmenu.h>

class KateSessionMenu : public KPanelMenu {
  TQ_OBJECT
  public:
    KateSessionMenu( TQWidget *parent=nullptr, const char *name=nullptr, const TQStringList& /*args*/=TQStringList() );
    ~KateSessionMenu();

  public slots:
    virtual void initialize();

  protected slots:
    virtual void slotExec( int id );
    void reloadSessionsList();

  private:
    TQStringList m_sessions;
    TQWidget *m_parent;
};

#endif // _KateSessionMenu_h_
