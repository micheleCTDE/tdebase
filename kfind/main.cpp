#include <tqdir.h>
#include <tqfile.h>

#include <tdeapplication.h>
#include <tdelocale.h>
#include <tdecmdlineargs.h>
#include <tdeaboutdata.h>
#include <kopenwith.h>

#include "kfinddlg.h"
#include "version.h"

static const char description[] =
	I18N_NOOP("TDE file find utility");

static TDECmdLineOptions options[] =
{
  { "+[searchpath]", I18N_NOOP("Path(s) to search"), nullptr },
  TDECmdLineLastOption
};

int main( int argc, char ** argv )
{
  TDELocale::setMainCatalogue("kfindpart");
  TDEAboutData aboutData( "kfind", I18N_NOOP("KFind"),
      KFIND_VERSION, description, TDEAboutData::License_GPL,
      I18N_NOOP("(c) 1998-2003, The KDE Developers"));

  aboutData.addAuthor("Eric Coquelle", I18N_NOOP("Current Maintainer"), "coquelle@caramail.com");
  aboutData.addAuthor("Mark W. Webb", I18N_NOOP("Developer"), "markwebb@adelphia.net");
  aboutData.addAuthor("Beppe Grimaldi", I18N_NOOP("UI Design & more search options"), "grimalkin@ciaoweb.it");
  aboutData.addAuthor("Martin Hartig");
  aboutData.addAuthor("Stephan Kulow", nullptr, "coolo@kde.org");
  aboutData.addAuthor("Mario Weilguni",nullptr, "mweilguni@sime.com");
  aboutData.addAuthor("Alex Zepeda",nullptr, "zipzippy@sonic.net");
  aboutData.addAuthor("Miroslav Fl�r",nullptr, "flidr@kky.zcu.cz");
  aboutData.addAuthor("Harri Porten",nullptr, "porten@kde.org");
  aboutData.addAuthor("Dima Rogozin",nullptr, "dima@mercury.co.il");
  aboutData.addAuthor("Carsten Pfeiffer",nullptr, "pfeiffer@kde.org");
  aboutData.addAuthor("Hans Petter Bieker", nullptr, "bieker@kde.org");
  aboutData.addAuthor("Waldo Bastian", I18N_NOOP("UI Design"), "bastian@kde.org");
  aboutData.addAuthor("Alexander Neundorf", nullptr, "neundorf@kde.org");
  aboutData.addAuthor("Clarence Dang", nullptr, "dang@kde.org");

  TDECmdLineArgs::init( argc, argv, &aboutData );
  TDECmdLineArgs::addCmdLineOptions( options );

  TDEApplication app;

  TDECmdLineArgs *args= TDECmdLineArgs::parsedArgs();

  KURL url;
  if (args->count() > 0)
    url = args->url(0);
  if (url.isEmpty())
    url = TQDir::currentDirPath();
  if (url.isEmpty())
    url = TQDir::homeDirPath();
  args->clear();

  KfindDlg kfinddlg(url, nullptr, "dialog");
  return kfinddlg.exec();
}


