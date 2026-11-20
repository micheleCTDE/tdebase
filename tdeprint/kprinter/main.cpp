/*
 *  This file is part of the KDE libraries
 *  Copyright (c) 2001 Michael Goffioul <tdeprint@swing.be>
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU Library General Public
 *  License version 2 as published by the Free Software Foundation.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public License
 *  along with this library; see the file COPYING.LIB.  If not, write to
 *  the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 *  Boston, MA 02110-1301, USA.
 **/

#include "printwrapper.h"

#include <tqtimer.h>
#include <tdeapplication.h>
#include <tdecmdlineargs.h>
#include <tdelocale.h>

static TDECmdLineOptions options[] =
{
	{ "c",                I18N_NOOP("Make an internal copy of the files to print"), nullptr},
	{ "P", nullptr, nullptr },
	{ "d <printer>",      I18N_NOOP("Printer/destination to print on"),      nullptr},
	{ "J", nullptr, nullptr },
	{ "t <title>",        I18N_NOOP("Title/Name for the print job" ),              nullptr},
	{ "#", nullptr, nullptr },
	{ "n <number>",       I18N_NOOP("Number of copies"), nullptr },
	{ "o <option=value>", I18N_NOOP("Printer option" ),                       nullptr},
	{ "j <mode>",         I18N_NOOP("Job output mode (gui, console, none)" ), "gui"},
	{ "system <printsys>",I18N_NOOP("Print system to use (lpd, cups)" ), nullptr},
	{ "stdin",            I18N_NOOP("Allow printing from STDIN" ),         nullptr},
	{ "nodialog",         I18N_NOOP("Do not show the print dialog (print directly)"), nullptr},
	{ "+file(s)",	      I18N_NOOP("Files to load" ),                        nullptr},
	TDECmdLineLastOption
};

extern "C" int TDE_EXPORT kdemain(int argc, char *argv[])
{
	TDECmdLineArgs::init(argc,argv,"kprinter",I18N_NOOP("KPrinter"),I18N_NOOP("A printer tool for TDE" ),"0.0.1");
	TDECmdLineArgs::addCmdLineOptions(options);
	TDEApplication	app;
	PrintWrapper	*wrap = new PrintWrapper;
	app.setMainWidget(wrap);
	TQTimer::singleShot(10,wrap,TQ_SLOT(slotPrint()));

	int	result = app.exec();
	delete wrap;

	return result;
}
