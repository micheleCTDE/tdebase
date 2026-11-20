#include <twin.h>
#include "testwin.h"

class QXEmbed;

TestWin::TestWin()
    : KSWidget(nullptr, nullptr, WStyle_Customize | WStyle_NoBorder | WX11BypassWM )
{
    setFocusPolicy(TQWidget::StrongFocus);
    KWin::setState( winId(), NET::StaysOnTop );
}

#include "testwin.moc"
