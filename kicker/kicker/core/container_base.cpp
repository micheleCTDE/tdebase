/*****************************************************************

Copyright (c) 1996-2000 the kicker authors. See file AUTHORS.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN
AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

******************************************************************/

#include <tqpopupmenu.h>

#include <tdeglobal.h>
#include <tdeconfig.h>
#include <kdebug.h>

#include "global.h"
#include "appletop_mnu.h"
#include "kicker.h"

#include "container_base.h"
#include "container_base.moc"

BaseContainer::BaseContainer( TQPopupMenu* appletOpMenu, TQWidget* parent, const char * name )
  : TQWidget( parent, name )
  , _dir(KPanelApplet::Up)
  , _orient(TQt::Horizontal)
  , _alignment(KPanelExtension::LeftTop)
  , _fspace(0)
  , _moveOffset(TQPoint(0,0))
  , _aid(TQString::null)
  , _actions(0)
  , m_immutable(false)
  , _opMnu(nullptr)
  , _appletOpMnu(appletOpMenu)
{
    setCursor(TQt::arrowCursor);
}

BaseContainer::~BaseContainer()
{
    delete _opMnu;
}

void BaseContainer::reparent(TQWidget* parent, WFlags f, const TQPoint& p, bool showIt)
{
    emit takeme(this);
    TQWidget::reparent(parent, f, p, showIt);
}

bool BaseContainer::isImmutable() const
{
    return m_immutable || Kicker::the()->isImmutable();
}

void BaseContainer::setImmutable(bool immutable)
{
    m_immutable = immutable;
    clearOpMenu();
}

void BaseContainer::loadConfiguration( TDEConfigGroup& group )
{
    setFreeSpace( TQMIN( group.readDoubleNumEntry( "FreeSpace2", 0 ), 1 ) );
    doLoadConfiguration( group );
}

void BaseContainer::saveConfiguration(TDEConfigGroup& group,
                                      bool layoutOnly) const
{
    if (isImmutable())
    {
        return;
    }

    // write positioning info
    group.writeEntry( "FreeSpace2", freeSpace() );
    // write type specific info
    doSaveConfiguration( group, layoutOnly );
}

void BaseContainer::configure(KPanelExtension::Orientation o,
                              KPanelApplet::Direction d)
{
    setBackgroundOrigin(AncestorOrigin);
    setOrientation(o);
    setPopupDirection(d);
    configure();
}

void BaseContainer::slotRemoved(TDEConfig* config)
{
    if (!config)
    {
        config = TDEGlobal::config();
    }

    config->deleteGroup(appletId().latin1());
    config->sync();
}

void BaseContainer::setAlignment(KPanelExtension::Alignment a)
{
    if (_alignment == a)
    {
        return;
    }

    _alignment = a;
    alignmentChange(a);
}

TQPopupMenu* BaseContainer::opMenu()
{
    if (!_opMnu)
    {
        _opMnu = createOpMenu();
    }

    return KickerLib::reduceMenu(_opMnu);
}

void BaseContainer::clearOpMenu()
{
    delete _opMnu;
    _opMnu = nullptr;
}

