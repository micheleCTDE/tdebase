#ifndef __TDELICENSE_DLG_H__
#define __TDELICENSE_DLG_H__

#include <kdialog.h>

class TDELicenseDlg : public KDialog
{
  TQ_OBJECT

public:
  TDELicenseDlg(TQWidget *parent = nullptr, const char *name = nullptr);

protected:
  static TQString readLicenseFile(const TQString &licenseName);
};

#endif
