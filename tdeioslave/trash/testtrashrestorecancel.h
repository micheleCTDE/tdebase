/* This file is part of the TDE project
   Copyright (C) 2026 Trinity Desktop Project
*/
#ifndef TESTTRASHRESTORECANCEL_H
#define TESTTRASHRESTORECANCEL_H

#include <tdeio/job.h>
#include <tqobject.h>
#include <tqstring.h>
#include <tqtimer.h>

class CancelController : public TQObject
{
    TQ_OBJECT
public:
    CancelController(TDEIO::Job* job, const TQString& cancelFile);
    int result() const { return m_result; }
public slots:
    void pollCancelFile();
    void jobFinished(TDEIO::Job* job);
private:
    TDEIO::Job* m_job;
    TQString m_cancelFile;
    TQTimer m_timer;
    int m_result;
};

#endif
