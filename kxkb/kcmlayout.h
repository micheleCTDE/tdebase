#ifndef __KCM_LAYOUT_H__
#define __KCM_LAYOUT_H__


#include <tdecmodule.h>

#include <tqstring.h>
#include <tqlistview.h>

#include "kxkbconfig.h"


class OptionListItem;
class LayoutIconManager;
class LayoutConfigWidget;
class XkbRules;

class LayoutConfig : public TDECModule
{
  TQ_OBJECT

public:
  LayoutConfig(TQWidget *parent = nullptr, const char *name = nullptr);
  virtual ~LayoutConfig();

  void initUI(bool modified = false);
  virtual TQString handbookDocPath() const;

public slots:
  void load();
  void save();
  void defaults();

protected:
  TQString createOptionString();
  void updateIndicator(TQListViewItem* selLayout);
  OptionListItem* itemForOption(TQString option);

protected slots:
  void moveUp();
  void moveDown();
  void hotkeyComboChanged();
  void variantChanged();
  void displayNameChanged(const TQString& name);
  void layoutSelChanged(TQListViewItem *);
  void loadRules();
  void updateLayoutCommand();
  void updateOptionsCommand();
  void updateHotkeyCombo();
  void updateHotkeyCombo(bool initial);
  void add();
  void remove();
  void resolveConflicts(TQListViewItem *lvi);

  void changed();

private:
  LayoutIconManager *m_icoMgr;
  LayoutConfigWidget* widget;

  XkbRules *m_rules;
  KxkbConfig m_kxkbConfig;
  TQDict<OptionListItem> m_optionGroups;
  bool m_forceGrpOverwrite;
  KKeyChooser *m_keyChooser;
  TDEGlobalAccel *keys;

  TQWidget* makeOptionsTab();
  TQWidget* makeShortcutsTab();
  void updateStickyLimit();
  static LayoutUnit getLayoutUnitKey(TQListViewItem *sel);
  void checkConflicts(OptionListItem *current, TQStringList conflicting,
                      TQStringList &conflicts);
};


#endif
