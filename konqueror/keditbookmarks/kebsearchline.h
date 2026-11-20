/* This file is part of the KDE project
   Copyright (C) 2005 Daniel Teske <teske@squorn.de>

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public
   License version 2 as published by the Free Software Foundation.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; see the file COPYING.  If not, write to
   the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
   Boston, MA 02110-1301, USA.
*/

#ifndef __kebsearchline_h
#define __kebsearchline_h

#include <tdelistviewsearchline.h>
#include <tqobject.h>

class KEBSearchLine : public TDEListViewSearchLine
{
    TQ_OBJECT
public:
    KEBSearchLine(TQWidget *parent = nullptr, TDEListView *listView = nullptr, const char *name = nullptr);

    KEBSearchLine(TQWidget *parent, const char *name);

    virtual ~KEBSearchLine();

    enum modes { EXACTLY, AND, OR } mmode;
    modes mode();
    void setMode(modes m);
    virtual void updateSearch(const TQString &s = TQString::null);

signals:
    void searchUpdated();

protected:

    virtual bool itemMatches(const TQListViewItem *item, const TQString &s) const;

private:
    mutable TQString lastpattern; // what was cached
    mutable TQStringList splitted; // cache of the splitted string
};

#endif
