/* This file is part of the TDE project
   Copyright (C) 2026 Trinity Desktop Project
*/
#include "testtrashrestorecancel.h"

#include <tdeapplication.h>
#include <tdecmdlineargs.h>
#include <kurl.h>
#include <tqdatastream.h>
#include <tqfile.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

CancelController::CancelController(TDEIO::Job* job, const TQString& cancelFile)
    : m_job(job), m_cancelFile(cancelFile), m_result(-1)
{
    connect(&m_timer, TQ_SIGNAL(timeout()), this, TQ_SLOT(pollCancelFile()));
    connect(m_job, TQ_SIGNAL(result(TDEIO::Job*)), this, TQ_SLOT(jobFinished(TDEIO::Job*)));
    m_timer.start(5);
}

void CancelController::pollCancelFile()
{
    if (!TQFile::exists(m_cancelFile)) return;
    TQFile::remove(m_cancelFile);
    fprintf(stderr, "cancel-client: calling TDEIO::Job::kill(false)\n");
    m_timer.stop();
    const char* marker = getenv("TDE_TRASH_JOB_CANCEL_MARKER");
    if (marker) {
        TQFile markerFile(TQString::fromLocal8Bit(marker));
        if (markerFile.open(IO_WriteOnly)) {
            markerFile.writeBlock("kill(false)\n", 12);
            markerFile.close();
        }
    }
    m_job->kill(false);
}

void CancelController::jobFinished(TDEIO::Job* job)
{
    m_result = job->error();
    tqApp->exit(0);
}

int main(int argc, char** argv)
{
    // This executable only drives a real TDEIO job for the isolated E2E
    // orchestrator. It is not a standalone regression test.
    const char *isolated = getenv("TDE_TRASH_TEST_ISOLATED");
    const char *xdg = getenv("TDE_TRASH_TEST_XDG");
    struct stat rootStat, markerStat;
    char markerContents[64] = {0};
    const char *markerName = "/.tde-trash-test-fixture";
    char markerPath[4096];
    bool validFixture = false;
    if (isolated && strcmp(isolated, "1") == 0 && xdg && xdg[0] == '/' &&
        snprintf(markerPath, sizeof(markerPath), "%s%s", xdg, markerName) < (int)sizeof(markerPath)) {
        int markerFd = ::open(markerPath, O_RDONLY | O_NOFOLLOW);
        if (markerFd >= 0) {
            const ssize_t amount = ::read(markerFd, markerContents, sizeof(markerContents) - 1);
            if (::fstat(markerFd, &markerStat) == 0 && ::lstat(xdg, &rootStat) == 0 &&
                S_ISDIR(rootStat.st_mode) && !S_ISLNK(rootStat.st_mode) && rootStat.st_uid == getuid() &&
                !(rootStat.st_mode & 0022) && S_ISREG(markerStat.st_mode) && markerStat.st_uid == getuid() &&
                !(markerStat.st_mode & 0077) && amount == 26 &&
                strcmp(markerContents, "TDE-TRASH-TEST-FIXTURE-v1\n") == 0)
                validFixture = true;
            ::close(markerFd);
        }
    }
    if (!validFixture || argc < 5) {
        fprintf(stderr, "testtrashrestorecancel is an auxiliary client; run it only through the isolated cancellation harness\n");
        return 2;
    }
    TDEApplication::disableAutoDcopRegistration();
    int tdeArgc = 1;
    char* tdeArgv[2] = { argv[0], 0 };
    TDECmdLineArgs::init(tdeArgc, tdeArgv, "trash-restore-cancel-client", 0, 0, 0, 0);
    TDEApplication app;

    KURL url(argv[1]);
    TQByteArray packed;
    TQDataStream stream(packed, IO_WriteOnly);
    const bool conditional = TQString::fromLocal8Bit(argv[4]) == "conditional";
    stream << (conditional ? (int)4 : (int)3) << url;
    TDEIO::Job* job = TDEIO::special(url, packed, false);
    if (conditional) {
        TDEIO::MetaData metadata;
        metadata["trash:expectedIdentity"] = TQString::fromLocal8Bit(argv[2]);
        job->setMetaData(metadata);
    }

    CancelController controller(job, TQString::fromLocal8Bit(argv[3]));
    app.exec();
    fprintf(stdout, "cancelled-restore-result=%d\n", controller.result());
    return controller.result() ? 1 : 0;
}

#include "testtrashrestorecancel.moc"
