/*
 *  Copyright (c) 2000 Matthias Elter <elter@kde.org>
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 */

#include <tqcombobox.h>

#include <dcopclient.h>
#include <tdeaboutdata.h>
#include <tdeapplication.h>
#include <tdecmodulecontainer.h>
#include <kdirwatch.h>
#include <kimageio.h>
#include <tdelistview.h>
#include <kstaticdeleter.h>
#include <tdestandarddirs.h>
#include <kdebug.h>

#include "hidingconfig.h"
#include "kickerSettings.h"
#include "lookandfeelconfig.h"
#include "menuconfig.h"
#include "positionconfig.h"

#include "main.h"
#include "main.moc"

#include <X11/Xlib.h>

KickerConfig *KickerConfig::m_self = nullptr;
static KStaticDeleter<KickerConfig> staticKickerConfigDeleter;

KickerConfig *KickerConfig::the()
{
    if (!m_self)
    {
        staticKickerConfigDeleter.setObject(m_self, new KickerConfig());
    }
    return m_self;
}

KickerConfig::KickerConfig(TQWidget *parent, const char *name)
  : TQObject(parent, name),
    DCOPObject("KickerConfig"),
    configFileWatch(new KDirWatch(this)),
    m_currentPanelIndex(0),
    m_activeTabs(0)
{
    m_screenNumber = tqt_xdisplay() ? DefaultScreen(tqt_xdisplay()) : 0;

    KickerSettings::instance(configName().latin1());

    init();

    tdeApp->dcopClient()->setNotifications(true);
    connectDCOPSignal("kicker", "kicker", "configSwitchToPanel(TQString)",
                      "jumpToPanel(TQString)", false);
    tdeApp->dcopClient()->send("kicker", "kicker", "configLaunched()", TQByteArray());

    connect(this, TQ_SIGNAL(hidingPanelChanged(int)),
            this, TQ_SLOT(setCurrentPanelIndex(int)));
    connect(this, TQ_SIGNAL(positionPanelChanged(int)),
            this, TQ_SLOT(setCurrentPanelIndex(int)));
}

KickerConfig::~KickerConfig()
{
    // TQValueList::setAutoDelete where for art thou?
    ExtensionInfoList::iterator it = m_extensionInfo.begin();
    while (it != m_extensionInfo.end())
    {
        ExtensionInfo* info = *it;
        it = m_extensionInfo.erase(it);
        delete info;
    }
}

// TODO: This is not true anymore:
// this method may get called multiple times during the life of the control panel!
void KickerConfig::init()
{
    disconnect(configFileWatch, TQ_SIGNAL(dirty(const TQString&)), this, TQ_SLOT(configChanged(const TQString&)));
    disconnect(configFileWatch, TQ_SIGNAL(created(const TQString&)), this, TQ_SLOT(configChanged(const TQString&)));
    configFileWatch->stopScan();
    for (ExtensionInfoList::iterator it = m_extensionInfo.begin();
         it != m_extensionInfo.end();
         ++it)
    {
        configFileWatch->removeFile((*it)->_configPath);
    }

    TQString configname = configName();
    TQString configpath = TDEGlobal::dirs()->findResource("config", configname);
    if (configpath.isEmpty())
       configpath = locateLocal("config", configname);
    // a private read-only copy, see refreshExtensionList()
    TDEConfig config(configname, true);

    if (m_extensionInfo.isEmpty())
    {
        // our list is empty, so add the main kicker config
        m_extensionInfo.append(new ExtensionInfo(TQString::null, configname, configpath));
    }
    else
    {
        // this isn't our first trip through here, which means we are reloading
        // so reload the kicker config (first we have to find it ;)
        ExtensionInfoList::iterator it = m_extensionInfo.begin();
        for (; it != m_extensionInfo.end(); ++it)
        {
            if (configpath == (*it)->_configPath)
            {
                (*it)->load();
                break;
            }
        }
    }
    configFileWatch->addFile(configpath);

    setupExtensionInfo(config, true, true);

    // TDEConfig saves kickerrc by writing a new file and renaming it over
    // the old one, which KDirWatch reports as created() instead of dirty()
    connect(configFileWatch, TQ_SIGNAL(dirty(const TQString&)), this, TQ_SLOT(configChanged(const TQString&)));
    connect(configFileWatch, TQ_SIGNAL(created(const TQString&)), this, TQ_SLOT(configChanged(const TQString&)));
    configFileWatch->startScan();
}

void KickerConfig::restartKicker()
{
    // Tell kicker to restart
    if (!tdeApp->dcopClient()->isAttached())
    {
        tdeApp->dcopClient()->attach();
    }
    TQCString appname;
    appname = "kicker";
    tdeApp->dcopClient()->send(appname, appname, "restart", TQString(""));
}

void KickerConfig::notifyKicker()
{
    kdDebug() << "KickerConfig::notifyKicker()" << endl;

    emit aboutToNotifyKicker();

    // Tell kicker about the new config file.
    if (!tdeApp->dcopClient()->isAttached())
    {
        tdeApp->dcopClient()->attach();
    }

    TQByteArray data;
    TQCString appname;

    if (m_screenNumber == 0)
    {
        appname = "kicker";
    }
    else
    {
        appname.sprintf("kicker-screen-%d", m_screenNumber);
    }

    tdeApp->dcopClient()->send(appname, appname, "configure()", data);
}

void KickerConfig::setupExtensionInfo(TDEConfig& config, bool checkExists, bool reloadIfExists)
{
    config.setGroup("General");
    TQStringList elist = config.readListEntry("Extensions2");

    // all of our existing extensions
    // we'll remove ones we find which are still there the oldExtensions, and delete
    // all the extensions that remain (e.g. are no longer active)
    ExtensionInfoList oldExtensions(m_extensionInfo);

    for (TQStringList::Iterator it = elist.begin(); it != elist.end(); ++it)
    {
        // extension id
        TQString group(*it);

        // is there a config group for this extension?
        if (!config.hasGroup(group) || group.contains("Extension") < 1)
        {
            continue;
        }

        // set config group
        config.setGroup(group);

        TQString df = TDEGlobal::dirs()->findResource("extensions", config.readEntry("DesktopFile"));
        TQString configname = config.readEntry("ConfigFile");
        TQString configpath = TDEGlobal::dirs()->findResource("config", configname);
        if (configpath.isEmpty() && !configname.isEmpty())
        {
            // the panel has not written its own file yet: still use a unique path
            configpath = locateLocal("config", configname);
        }

        if (checkExists)
        {
            ExtensionInfoList::iterator extIt = m_extensionInfo.begin();
            for (; extIt != m_extensionInfo.end(); ++extIt)
            {
                if (configpath == (*extIt)->_configPath)
                {
                    // we have found it in the config file and it exists
                    // so remove it from our list of existing extensions
                    oldExtensions.remove(*extIt);
                    if (reloadIfExists)
                    {
                        (*extIt)->load();
                    }
                    break;
                }
            }

            if (extIt != m_extensionInfo.end())
            {
                continue;
            }
        }

        configFileWatch->addFile(configpath);
        ExtensionInfo* info = new ExtensionInfo(df, configname, configpath);
        m_extensionInfo.append(info);
        emit extensionAdded(info);
    }

    if (checkExists)
    {
        // now remove all the left overs that weren't in the file
        ExtensionInfoList::iterator extIt = oldExtensions.begin();
        for (; extIt != oldExtensions.end(); ++extIt)
        {
            // don't remove the kickerrc!
            if (!(*extIt)->_configPath.endsWith(configName()))
            {
                removeExtensionInfo(*extIt);
            }
        }
    }
}

void KickerConfig::removeExtensionInfo(ExtensionInfo* info)
{
    int index = m_extensionInfo.findIndex(info);
    if (index < 0)
    {
        return;
    }

    // keep the shared selection on the same panel, or fall back to the main panel
    if (static_cast<uint>(index) == m_currentPanelIndex)
    {
        m_currentPanelIndex = 0;
    }
    else if (static_cast<uint>(index) < m_currentPanelIndex)
    {
        --m_currentPanelIndex;
    }

    configFileWatch->removeFile(info->_configPath);

    // Remove the entry before notifying the tabs, so that they rebuild their
    // lists without it, and delete it only afterwards, so that they can still
    // compare it with the panel they show.
    m_extensionInfo.remove(info);
    emit extensionRemoved(info);
    delete info;
}

void KickerConfig::refreshExtensionList(bool reloadExisting)
{
    // Read kickerrc through a private read-only object: reparsing kicker's
    // shared config object would write its unsaved changes to the file.
    TDEConfig config(configName(), true);
    if (reloadExisting && !m_extensionInfo.isEmpty())
    {
        // the main panel is not listed in Extensions2
        m_extensionInfo.first()->load();
    }
    setupExtensionInfo(config, true, reloadExisting);
}

void KickerConfig::registerTab()
{
    // The Arrangement and Hiding tabs are registered while they exist, and
    // the dialog deletes them when it is closed. So the first tab of a new
    // dialog reloads all values from disk: changes discarded with Cancel
    // must not come back. A tab opened later in the same dialog must not
    // reload, or it would discard the changes made in the other tab.
    if (m_activeTabs == 0)
    {
        refreshExtensionList(true);
    }
    ++m_activeTabs;
}

void KickerConfig::unregisterTab()
{
    // static: at shutdown a tab can be deleted after the singleton,
    // and the() must not create a new one then
    if (m_self && m_self->m_activeTabs > 0)
    {
        --m_self->m_activeTabs;
    }
}

void KickerConfig::configChanged(const TQString& configPath)
{
    if (configPath.endsWith(configName()))
    {
        refreshExtensionList();
    }

    // find the extension and change it
    for (ExtensionInfoList::iterator it = m_extensionInfo.begin(); it != m_extensionInfo.end(); ++it)
    {
        if (configPath == (*it)->_configPath)
        {
            emit extensionAboutToChange(configPath);
            (*it)->configChanged();
            break;
        }
    }

    emit extensionChanged(configPath);
}

static TQString positionLabel(int position)
{
    switch (position)
    {
        case KPanelExtension::Left:   return i18n("screen edge", "Left");
        case KPanelExtension::Right:  return i18n("screen edge", "Right");
        case KPanelExtension::Top:    return i18n("screen edge", "Top");
        case KPanelExtension::Bottom: return i18n("screen edge", "Bottom");
        default:                      return TQString::null;
    }
}

// All child panels are called "Panel". If names repeat, add the screen edge
// and, if several such panels share an edge, a number: "Panel (Bottom) #2".
// The saved edge is used, not a change that is still pending in the dialog.
TQString KickerConfig::extensionDisplayName(const ExtensionInfo* info) const
{
    int sameName = 0;
    int sameEdge = 0;
    int number = 0;
    for (ExtensionInfoList::const_iterator it = m_extensionInfo.begin();
         it != m_extensionInfo.end(); ++it)
    {
        if ((*it)->_name != info->_name)
        {
            continue;
        }
        ++sameName;
        if ((*it)->_orig_position == info->_orig_position)
        {
            ++sameEdge;
            if (*it == info)
            {
                number = sameEdge;
            }
        }
    }

    if (sameName < 2)
    {
        return info->_name;
    }

    TQString label = info->_name;
    TQString edge = positionLabel(info->_orig_position);
    if (!edge.isEmpty())
    {
        label = i18n("panel name (screen edge)", "%1 (%2)").arg(label, edge);
    }
    if (sameEdge > 1)
    {
        label = i18n("panel label #number", "%1 #%2").arg(label, TQString::number(number));
    }
    return label;
}

void KickerConfig::populateExtensionInfoList(TQComboBox* list)
{
    list->clear();
    for (ExtensionInfoList::iterator it = m_extensionInfo.begin(); it != m_extensionInfo.end(); ++it)
    {
       list->insertItem(extensionDisplayName(*it));
    }
}

const ExtensionInfoList& KickerConfig::extensionsInfo()
{
    return m_extensionInfo;
}

void KickerConfig::reloadExtensionInfo()
{
    for (ExtensionInfoList::iterator it = m_extensionInfo.begin(); it != m_extensionInfo.end(); ++it)
    {
       (*it)->load();
    }

    emit extensionInfoChanged();
}

void KickerConfig::saveExtentionInfo()
{
    for (ExtensionInfoList::iterator it = m_extensionInfo.begin(); it != m_extensionInfo.end(); ++it)
    {
       (*it)->save();
    }
}

void KickerConfig::jumpToPanel(const TQString& panelConfig)
{
    // the panel may be so new that KDirWatch has not reported it yet
    refreshExtensionList();

    ExtensionInfoList::iterator it = m_extensionInfo.begin();
    int index = 0;
    for (; it != m_extensionInfo.end(); ++it, ++index)
    {
        if ((*it)->_configFile == panelConfig)
        {
            break;
        }
    }

    if (it == m_extensionInfo.end())
    {
        return;
    }

    kdDebug() << "KickerConfig::jumpToPanel: index=" << index << endl;

    emit hidingPanelChanged(index);
    emit positionPanelChanged(index);
}

TQString KickerConfig::configName()
{
    if (m_screenNumber == 0)
    {
        return "kickerrc";
    }
    else
    {
        return TQString("kicker-screen-%1rc").arg(m_screenNumber);
    }
}

void KickerConfig::setCurrentPanelIndex(int index)
{
    m_currentPanelIndex = index;
}

TQString KickerConfig::quickHelp() const
{
    return i18n("<h1>Panel</h1> Here you can configure the TDE panel (also"
                " referred to as 'kicker'). This includes options like the position and"
                " size of the panel, as well as its hiding behavior and its looks.<p>"
                " Note that you can also access some of these options directly by clicking"
                " on the panel, e.g. dragging it with the left mouse button or using the"
                " context menu on right mouse button click. This context menu also offers you"
                " manipulation of the panel's buttons and applets.");
}

TDEAboutData *KickerConfig::aboutData()
{
    // the TDEAboutDatas are deleted by the TDECModules
    TDEAboutData *about
          = new TDEAboutData(I18N_NOOP("kcmkicker"),
                           I18N_NOOP("TDE Panel Control Module"),
                           nullptr, nullptr, TDEAboutData::License_GPL,
                           I18N_NOOP("(c) 2009 - 2014 Timothy Pearson\n"
                                     "(c) 1999 - 2001 Matthias Elter\n"
                                     "(c) 2002 - 2003 Aaron J. Seigo"));

    about->addAuthor("Timothy Pearson", nullptr, "kb9vqf@pearsoncomputing.net");
    about->addAuthor("Aaron J. Seigo", nullptr, "aseigo@kde.org");
    about->addAuthor("Matthias Elter", nullptr, "elter@kde.org");

    return about;
}

extern "C"
{
    TDE_EXPORT TDECModule *create_kicker(TQWidget *parent, const char *name)
    {
        TDECModuleContainer *container = new TDECModuleContainer(parent, "kcmkicker");
        container->addModule("kicker_config_arrangement");
        container->addModule("kicker_config_hiding");
        container->addModule("kicker_config_menus");
        container->addModule("kicker_config_appearance");
        return container;
    }

    TDE_EXPORT TDECModule *create_kicker_arrangement(TQWidget *parent, const char * /*name*/)
    {
        TDEGlobal::dirs()->addResourceType("extensions", TDEStandardDirs::kde_default("data") +
                                         "kicker/extensions");
        return new PositionConfig(parent, "kcmkicker");
    }

    TDE_EXPORT TDECModule *create_kicker_hiding(TQWidget *parent, const char * /*name*/)
    {
        TDEGlobal::dirs()->addResourceType("extensions", TDEStandardDirs::kde_default("data") +
                                         "kicker/extensions");
        return new HidingConfig(parent, "kcmkicker");
    }

    TDE_EXPORT TDECModule *create_kicker_menus(TQWidget *parent, const char * /*name*/)
    {
        return new MenuConfig(parent, "kcmkicker");
    }

    TDE_EXPORT TDECModule *create_kicker_appearance(TQWidget *parent, const char * /*name*/)
    {
        KImageIO::registerFormats();
        TDEGlobal::dirs()->addResourceType("tiles", TDEStandardDirs::kde_default("data") +
                "kicker/tiles");
        TDEGlobal::dirs()->addResourceType("hb_pics", TDEStandardDirs::kde_default("data") +
                "kcmkicker/pics");
        return new LookAndFeelConfig(parent, "kcmkicker");
    }
}
