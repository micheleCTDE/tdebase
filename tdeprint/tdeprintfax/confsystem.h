/*
 *   tdeprintfax - a small fax utility
 *   Copyright (C) 2001  Michael Goffioul
 *
 *   This program is free software; you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation; either version 2 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program; if not, write to the Free Software
 *   Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 *
 */

#ifndef CONFSYSTEM_H
#define CONFSYSTEM_H

#include <tqwidget.h>
#include <tqstringlist.h>

class TQLineEdit;
class TQComboBox;

class ConfSystem : public TQWidget
{
	TQ_OBJECT
public:
	ConfSystem(TQWidget *parent = nullptr, const char *name = nullptr);

	void load();
	void save();

protected slots:
	void slotSystemChanged(int);
	void slotDeviceChanged(int);

private:
	TQComboBox	*m_system, *m_device;
	TQLineEdit	*m_command, *m_server, *m_device_edit;
	TQStringList	m_commands;
	int		m_current;
};

#endif
