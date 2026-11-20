#ifndef KSWIDGET_H
#define KSWIDGET_H

#include <qxembed.h>
#include <X11/X.h>

class KSWidget : public QXEmbed
{
    TQ_OBJECT
public:
    KSWidget( TQWidget *parent = nullptr, const char* name = nullptr, int flags = 0 );
    virtual ~KSWidget();
private:
    Colormap colormap;
};

#endif
