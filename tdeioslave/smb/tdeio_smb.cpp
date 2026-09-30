/////////////////////////////////////////////////////////////////////////////
//
// Project:     SMB tdeioslave for KDE2
//
// File:        Top level implementation file for tdeio_smb.cpp
//
// Abstract:    member function implementations for SMBSlave
//
// Author(s):   Matthew Peterson <mpeterson@caldera.com>
//
//---------------------------------------------------------------------------
//
// Copyright (c) 2000  Caldera Systems, Inc.
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of the GNU General Public License as published by the
// Free Software Foundation; either version 2.1 of the License, or
// (at your option) any later version.
//
//     This program is distributed in the hope that it will be useful,
//     but WITHOUT ANY WARRANTY; without even the implied warranty of
//     MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//     GNU Lesser General Public License for more details.
//
//     You should have received a copy of the GNU General Public License
//     along with this program; see the file COPYING.  If not, please obtain
//     a copy from http://www.gnu.org/copyleft/gpl.html
//
/////////////////////////////////////////////////////////////////////////////

#include "tdeio_smb.h"
#include "tdeio_smb_internal.h"

#include <tdeapplication.h>
#include <tdecmdlineargs.h>

static const TDECmdLineOptions options[] =
{
    { "+protocol", I18N_NOOP( "Protocol name" ), 0 },
    { "+pool", I18N_NOOP( "Socket name" ), 0 },
    { "+app", I18N_NOOP( "Socket name" ), 0 },
    TDECmdLineLastOption
};

//===========================================================================
SMBSlave::SMBSlave(const TQCString& pool, const TQCString& app)
    : SlaveBase( "smb", pool, app )
{
    m_dnssd_browse_finished = false;
    m_wsd_browse_finished = false;
    m_discovery_waiting = false;
    m_initialized_smbc = false;

    //read in the default workgroup info...
    reparseConfiguration();

    //initialize the library...
    auth_initialize_smbc();
}


//===========================================================================
SMBSlave::~SMBSlave()
{
}


//===========================================================================
// pointer to the slave created in kdemain
SMBSlave* G_TheSlave;

//===========================================================================
int TDE_EXPORT kdemain( int argc, char **argv )
{

    if( argc != 4 )
    {
        kdDebug(TDEIO_SMB) << "Usage: tdeio_smb protocol domain-socket1 domain-socket2"
                  << endl;
        return -1;
    }

    TDECmdLineArgs::init(argc, argv, "tdeio_smb", 0, 0, 0, 0);
    TDECmdLineArgs::addCmdLineOptions(options);
    TDEApplication app(false, false, false);

    TDECmdLineArgs *args = TDECmdLineArgs::parsedArgs();
    SMBSlave slave(args->arg(1), args->arg(2));

    G_TheSlave = &slave;
    slave.dispatchLoop();

    return 0;
}

