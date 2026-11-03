/****************************************************************************
 * Konsole session state icon sizing
 *
 * Copyright (C) 2026 Trinity Desktop Project
 ****************************************************************************/

#ifndef KONSOLE_SESSIONICON_P_H
#define KONSOLE_SESSIONICON_P_H

#include <tqapplication.h>
#include <tqimage.h>
#include <tqpixmap.h>

static inline TQPixmap konsoleSessionStateIcon(const TQPixmap &icon)
{
    const int maxIconSize = TQApplication::scaleUiDimension(16);
    if (icon.width() <= maxIconSize && icon.height() <= maxIconSize)
        return icon;

    TQPixmap scaled;
    scaled.convertFromImage(TQImage(icon.convertToImage()).smoothScale(maxIconSize,
                                                                       maxIconSize));
    return scaled;
}

#endif
