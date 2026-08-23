/***************************************************************************
                          tdepersonalizer.h  -  description
                             -------------------
    begin                : Die Mai 22 17:24:18 CEST 2001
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

#ifndef TDEPERSONALIZER_H
#define TDEPERSONALIZER_H

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <tdeapplication.h>
#include <kwizard.h>


/** prototypes */
class KLanguageCombo;
class TDELocale;
class KCountryPage;
class KOSPage;
class KEyeCandyPage;
class TDEStylePage;
class KRefinePage;

/** TDEPersonalizer is the base class of the project */
class TDEPersonalizer : public KWizard {
	TQ_OBJECT
public:
	/** construtor */
	TDEPersonalizer(TQWidget* parent=0, const char *name=0);
	/** destructor */
	~TDEPersonalizer();

	virtual void next();
	virtual void back();

	/** this session is restarted, so we want to start with ospage */
	void restarted();

	/** TDEPersonalizer is running before Trinity is started */
	static void setBeforeSession();
	static bool beforeSession() { return before_session; }

public slots: // Public slots
	/** calls all save functions after resetting all features/ OS/ theme selections to Trinity default */
	void setDefaults();
	/** the cancel button is connected to the reject() slot of TQDialog,
	*  so we have to reimplement this here to add a dialogbox to
	*  ask if we really want to quit the wizard.
	*/
	void reject();
	/** maybe call a dialog that the wizard has finished.
	* Calls applySettings() to save the current selection.
	*/
	void accept();
	/** We need this to use it in a TQTimer */
	void slotNext();

private:
	void setPosition();
	void delayedRestart();

private:
	KCountryPage* countrypage;
	KOSPage* ospage;
	KEyeCandyPage* eyecandy;
	TDEStylePage* stylepage;
	KRefinePage* refinepage;
	TDELocale* locale;
	bool os_dirty, eye_dirty, style_dirty;
	static bool before_session;

protected slots: // Public slots
	/** restart TDEPersonalizer to run it in new language */
	void slotRestart();
	/** refresh the visible first page after its language selection changes */
	void slotCountryPageLanguageChanged();

protected: // Protected methods
	// the close button on the titlebar sets e->accept() which we do not want.
	virtual void closeEvent(TQCloseEvent*);
	bool askClose();
};

#endif
