/*  This file is part of the TDE libraries
    Copyright (C) 2026 Sebastião Guerra <sebastiao.luiz.guerra@gmail.com>

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Library General Public
    License as published by the Free Software Foundation; either
    version 2 of the License, or (at your option) any later version.
*/

#ifndef THUMBNAILERPROCESS_H
#define THUMBNAILERPROCESS_H

#include <tqimage.h>
#include <tqstring.h>

class ThumbnailerProcess
{
public:
    ThumbnailerProcess();
    ~ThumbnailerProcess();

    bool create(const TQString &descriptorPath, const TQString &mimeType,
                const TQString &inputPath, int width, int height,
                TQImage &image);

    bool wasCancelled() const;
    bool forcedShutdown() const;
    void finishForcedShutdown();

private:
    bool m_installedHandlers;
};

#endif
