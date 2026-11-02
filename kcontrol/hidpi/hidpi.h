/*
 *  Copyright (C) 2026 Trinity Desktop Project
 *  This file is part of the Trinity Desktop Environment.
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef KCONTROL_HIDPI_H
#define KCONTROL_HIDPI_H

#include <tdecmodule.h>

class TQComboBox;

class HiDPIConfig : public TDECModule
{
    TQ_OBJECT

public:
    HiDPIConfig(TQWidget *parent, const char *name, const TQStringList &args);

    void load();
    void save();
    void defaults();

private slots:
    void slotScaleChanged(int);

private:
    TQComboBox *m_scale;
};

#endif
