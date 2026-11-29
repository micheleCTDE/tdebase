/* This file is part of the Trinity Desktop Environment
   Copyright (C) 2026 Trinity Desktop Project

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 2 of the License, or
   (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, write to the Free Software
   Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA
   02110-1301, USA.
*/

#ifndef __konq_operations_p_h__
#define __konq_operations_p_h__

#include "konq_operations.h"
#include <tdeio/job.h>

// Internal operation records keep each selected URL and its identity paired.
// An incomplete parallel identity list therefore cannot become a legacy op.
struct TrashOperationItem
{
    enum IdentityStatus { IdentityUnknown, IdentityLegacy, IdentityInvalid,
                          IdentityUnavailable, IdentityValid };
    TrashOperationItem() : status( IdentityUnknown ) {}
    TrashOperationItem( const KURL& itemURL, const TQString& itemIdentity )
        : url( itemURL ), identity( itemIdentity ),
          status( itemIdentity.isEmpty() ? IdentityUnknown : IdentityValid ) {}

    KURL url;
    TQString identity;
    IdentityStatus status;
};

class KonqConditionalTrashDeleteJob : public TDEIO::Job
{
    TQ_OBJECT
public:
    KonqConditionalTrashDeleteJob( const TQValueList<TrashOperationItem>& items,
                                   bool showProgressInfo );

protected slots:
    void slotStart();
    void slotResult( TDEIO::Job* job );

private:
    void notifyTrashDirectory();
    const TQValueList<TrashOperationItem> m_items;
    int m_index;
    bool m_notified;
};

class KonqConditionalMultiRestoreJob : public TDEIO::Job
{
    TQ_OBJECT
public:
    KonqConditionalMultiRestoreJob( const TQValueList<TrashOperationItem>& items,
                                    bool showProgressInfo );

protected slots:
    void slotStart();
    void slotResult( TDEIO::Job* job );

private:
    void notifyTrashItems();
    const TQValueList<TrashOperationItem> m_items;
    int m_index;
};

#endif
