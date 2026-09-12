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

#include <tdelocale.h>

#include "extensionmanager.h"
#include "pluginmanager.h"

#include "addextension_mnu.h"
#include "addextension_mnu.moc"

PanelAddExtensionMenu::PanelAddExtensionMenu(TQWidget *parent, const char *name)
    : TQPopupMenu(parent, name),
      m_duplicatePanelId(-1)
{
    setCheckable(true);
    connect(this, TQ_SIGNAL(activated(int)), TQ_SLOT(slotExec(int)));
    connect(this, TQ_SIGNAL(aboutToShow()), TQ_SLOT(slotAboutToShow()));
}

void PanelAddExtensionMenu::slotAboutToShow()
{
    clear();

    extensions = PluginManager::extensions();

    AppletInfo::List::const_iterator it = extensions.constBegin();
    for( int i = 0; it != extensions.constEnd(); ++it, ++i ) {
        const AppletInfo& ai = (*it);
        insertItem( ai.name().replace( "&", "&&" ), i );
        if ( ai.isUniqueApplet() && PluginManager::the()->hasInstance(ai) ) {
            setItemEnabled( i, false );
            setItemChecked( i, true );
        }
    }

    insertSeparator();
    m_duplicatePanelId = extensions.count();
    insertItem(i18n("Duplicate Current Panel"), m_duplicatePanelId);
}

void PanelAddExtensionMenu::slotExec(int id)
{
    if (id == m_duplicatePanelId)
    {
        TQWidget* panel = dynamic_cast<TQWidget*>(parent());
        ExtensionContainer* source = panel ?
            dynamic_cast<ExtensionContainer*>(panel->topLevelWidget()) : 0;
        ExtensionManager::the()->duplicatePanel(source);
        return;
    }

    if (id < 0 || id >= static_cast<int>(extensions.count()))
    {
        return;
    }

    ExtensionManager::the()->addExtension( extensions[id].desktopFile() );
}
