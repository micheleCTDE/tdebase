/*
 *  Copyright (C) 2026 Trinity Desktop Project
 *  This file is part of the Trinity Desktop Environment.
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#include <tqcombobox.h>
#include <tqlabel.h>
#include <tqlayout.h>

#include <tdecmodule.h>
#include <tdeconfig.h>
#include <tdelocale.h>
#include <kdialog.h>
#include <kgenericfactory.h>

#include "hidpi.h"

typedef KGenericFactory<HiDPIConfig, TQWidget> HiDPIFactory;
K_EXPORT_COMPONENT_FACTORY(kcm_hidpi, HiDPIFactory("kcmhidpi"))

static const char *scaleValues[] = {
    "disabled", "1.0", "1.25", "1.5", "1.75", "2.0"
};

HiDPIConfig::HiDPIConfig(TQWidget *parent, const char *name,
                         const TQStringList &)
    : TDECModule(parent, name), m_scale(0)
{
    TQVBoxLayout *layout = new TQVBoxLayout(this, 0, KDialog::spacingHint());
    TQHBoxLayout *row = new TQHBoxLayout(layout);
    row->addWidget(new TQLabel(i18n("Interface scale:"), this));

    m_scale = new TQComboBox(this, "uiScaleCombo");
    m_scale->insertItem(i18n("Disabled (legacy size)"));
    m_scale->insertItem(i18n("100%"));
    m_scale->insertItem(i18n("125%"));
    m_scale->insertItem(i18n("150%"));
    m_scale->insertItem(i18n("175%"));
    m_scale->insertItem(i18n("200%"));
    row->addWidget(m_scale);
    row->addStretch(1);

    layout->addWidget(new TQLabel(
        i18n("This experimental, process-wide scale is separate from font DPI. "
             "It is applied when applications start; log out and back in after "
             "changing this setting."), this, "uiScaleRestartNotice"));
    layout->addStretch(1);

    connect(m_scale, TQ_SIGNAL(activated(int)), this, TQ_SLOT(slotScaleChanged(int)));
    load();
}

void HiDPIConfig::load()
{
    TDEConfig config("kcmhidpi", true, false);
    config.setGroup("General");
    const TQString value = config.readEntry("Scale", "disabled");
    int index = 0;
    for (unsigned int i = 0; i < sizeof(scaleValues) / sizeof(scaleValues[0]); ++i) {
        if (value == scaleValues[i]) {
            index = i;
            break;
        }
    }
    m_scale->setCurrentItem(index);
    emit changed(false);
}

void HiDPIConfig::save()
{
    TDEConfig config("kcmhidpi", false, false);
    config.setGroup("General");
    config.writeEntry("Scale", scaleValues[m_scale->currentItem()]);
    config.sync();
    emit changed(false);
}

void HiDPIConfig::defaults()
{
    m_scale->setCurrentItem(0);
    emit changed(true);
}

void HiDPIConfig::slotScaleChanged(int)
{
    emit changed(true);
}

#include "hidpi.moc"
