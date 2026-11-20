/*
 *  This file is part of the TDE Help Center
 *
 *  Copyright (C) 2002 Frerich Raabe <raabe@kde.org>
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */
#ifndef TREEBUILDER_H
#define TREEBUILDER_H

#include "tqobject.h"

#include <kurl.h>

namespace KHC
{

class NavigatorItem;
class TreeBuilder : public TQObject
{
	TQ_OBJECT
	public:
		TreeBuilder( TQObject *parent, const char *name = nullptr );

		virtual void build( NavigatorItem *item ) = 0;

  public slots:
    virtual void selectURL( const TQString &url );

  signals:
    void urlSelected( const KURL &url );
};

}

#endif // TREEBUILDER_H
