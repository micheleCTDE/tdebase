/***************************************************************************
                          kcountrypage.h  -  description
                             -------------------
    begin                : Tue May 22 2001
    copyright            : (C) 2001 by Ralf Nolden
    email                : nolden@kde.org
 ***************************************************************************/

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#ifndef KCOUNTRYPAGE_H
#define KCOUNTRYPAGE_H

#include "kcountrypagedlg.h"

class TQStringList;
class KLanguageButton;
class KFindLanguage;

/**Abstract class for the first wizard page. Sets the according selection on save()
  *@author Ralf Nolden
  */

class KCountryPage : public KCountryPageDlg  {
	TQ_OBJECT
public:
	KCountryPage(TQWidget *parent=nullptr, const char *name=nullptr);
	~KCountryPage();

	void loadCountryList(KLanguageButton *combo);
	void fillLanguageMenu(KLanguageButton *combo);
	/** No descriptions */
	bool save(KLanguageButton *comboCountry, KLanguageButton *comboLang);

	/** we need this to decide, if we need to restart kp */
	bool b_savedLanguageChanged;
	bool b_startedLanguageChanged;

signals:
	void countryLanguageChanged();

private:
	TQStringList langs;
	TQString s_oldlocale;
	KFindLanguage *flang;

private slots: // Private slots
	void setLangForCountry(const TQString &);
	void setLanguageChanged();

};

#endif
