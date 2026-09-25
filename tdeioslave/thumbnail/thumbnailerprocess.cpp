/*  This file is part of the TDE libraries
    Copyright (C) 2026 Sebastião Guerra <sebastiao.luiz.guerra@gmail.com>

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Library General Public
    License as published by the Free Software Foundation; either
    version 2 of the License, or (at your option) any later version.
*/

#include "thumbnailerprocess.h"

#include <signal.h>
#include <unistd.h>

#include <kshell.h>
#include <kurl.h>
#include <tdetempfile.h>
#include <tdeprocess.h>
#include <tdeio/externalthumbnailer.h>

namespace
{

static volatile sig_atomic_t activeProcessGroup = 0;
static volatile sig_atomic_t cancellationReceived = 0;
static volatile sig_atomic_t alarmReceived = 0;
static volatile sig_atomic_t cancellationSignal = 0;
static struct sigaction previousTermAction;
static struct sigaction previousIntAction;
static struct sigaction previousQuitAction;
static struct sigaction previousAlarmAction;
static bool handlersInstalled = false;

static void callPreviousHandler(const struct sigaction &action, int signalNumber)
{
    if (action.sa_flags & SA_SIGINFO)
    {
        if (action.sa_sigaction && action.sa_handler != SIG_DFL &&
            action.sa_handler != SIG_IGN)
            action.sa_sigaction(signalNumber, 0, 0);
    }
    else if (action.sa_handler != SIG_DFL && action.sa_handler != SIG_IGN &&
             action.sa_handler)
        action.sa_handler(signalNumber);
}

static void thumbnailerAlarmHandler(int signalNumber)
{
    alarmReceived = 1;
    sig_atomic_t processGroup = activeProcessGroup;
    if (processGroup > 0)
        kill(-processGroup, SIGKILL);
    // The saved SlaveBase alarm handler is called after the child has been
    // reaped and the temporary output has been removed.
    (void)signalNumber;
}

static void thumbnailerTerminationHandler(int signalNumber)
{
    cancellationReceived = 1;
    cancellationSignal = signalNumber;
    sig_atomic_t processGroup = activeProcessGroup;
    if (processGroup > 0)
        kill(-processGroup, SIGTERM);

    if (signalNumber == SIGTERM)
        callPreviousHandler(previousTermAction, signalNumber);
    else if (signalNumber == SIGINT)
        callPreviousHandler(previousIntAction, signalNumber);
    else if (signalNumber == SIGQUIT)
        callPreviousHandler(previousQuitAction, signalNumber);

    // SlaveBase's handler resets SIGALRM before arming its five-second
    // shutdown alarm. Reinstall our forwarding handler while preserving that
    // alarm so an uncooperative child group is killed before the slave exits.
    alarm(5);
    struct sigaction action;
    action.sa_handler = thumbnailerAlarmHandler;
    sigemptyset(&action.sa_mask);
    sigaddset(&action.sa_mask, SIGTERM);
    sigaddset(&action.sa_mask, SIGINT);
    sigaddset(&action.sa_mask, SIGQUIT);
    sigaddset(&action.sa_mask, SIGALRM);
    action.sa_flags = 0;
    sigaction(SIGALRM, &action, 0);
}

static struct sigaction makeAction(void (*handler)(int))
{
    struct sigaction action;
    action.sa_handler = handler;
    sigemptyset(&action.sa_mask);
    sigaddset(&action.sa_mask, SIGTERM);
    sigaddset(&action.sa_mask, SIGINT);
    sigaddset(&action.sa_mask, SIGQUIT);
    sigaddset(&action.sa_mask, SIGALRM);
    action.sa_flags = 0;
    return action;
}

static bool installHandlers()
{
    if (handlersInstalled)
        return false;

    cancellationReceived = 0;
    alarmReceived = 0;
    cancellationSignal = 0;
    activeProcessGroup = 0;

    if (sigaction(SIGTERM, 0, &previousTermAction) == -1 ||
        sigaction(SIGINT, 0, &previousIntAction) == -1 ||
        sigaction(SIGQUIT, 0, &previousQuitAction) == -1 ||
        sigaction(SIGALRM, 0, &previousAlarmAction) == -1)
        return false;

    struct sigaction terminationAction = makeAction(thumbnailerTerminationHandler);
    struct sigaction alarmAction = makeAction(thumbnailerAlarmHandler);
    if (sigaction(SIGTERM, &terminationAction, 0) == -1)
        return false;
    if (sigaction(SIGINT, &terminationAction, 0) == -1)
    {
        sigaction(SIGTERM, &previousTermAction, 0);
        return false;
    }
    if (sigaction(SIGQUIT, &terminationAction, 0) == -1)
    {
        sigaction(SIGTERM, &previousTermAction, 0);
        sigaction(SIGINT, &previousIntAction, 0);
        return false;
    }
    if (sigaction(SIGALRM, &alarmAction, 0) == -1)
    {
        sigaction(SIGTERM, &previousTermAction, 0);
        sigaction(SIGINT, &previousIntAction, 0);
        sigaction(SIGQUIT, &previousQuitAction, 0);
        return false;
    }

    handlersInstalled = true;
    return true;
}

static void restoreHandlers()
{
    if (!handlersInstalled)
        return;

    if (cancellationReceived)
    {
        struct sigaction ignored = makeAction(SIG_IGN);
        if (cancellationSignal == SIGTERM)
            sigaction(SIGTERM, &ignored, 0);
        else
            sigaction(SIGTERM, &previousTermAction, 0);
        if (cancellationSignal == SIGINT)
            sigaction(SIGINT, &ignored, 0);
        else
            sigaction(SIGINT, &previousIntAction, 0);
        if (cancellationSignal == SIGQUIT)
            sigaction(SIGQUIT, &ignored, 0);
        else
            sigaction(SIGQUIT, &previousQuitAction, 0);
        struct sigaction defaultAlarm = makeAction(SIG_DFL);
        sigaction(SIGALRM, &defaultAlarm, 0);
    }
    else
    {
        sigaction(SIGTERM, &previousTermAction, 0);
        sigaction(SIGINT, &previousIntAction, 0);
        sigaction(SIGQUIT, &previousQuitAction, 0);
        sigaction(SIGALRM, &previousAlarmAction, 0);
    }
    handlersInstalled = false;
}

static bool expandArguments(const TQStringList &tokens, const TQString &inputPath,
                            const TQString &outputPath, int size,
                            TQStringList &arguments)
{
    KURL inputUrl;
    inputUrl.setPath(inputPath);
    const TQString inputUri = inputUrl.url();
    const TQString sizeString = TQString::number(size);
    bool hasInput = false;
    bool hasOutput = false;

    for (TQStringList::ConstIterator token = tokens.begin(); token != tokens.end(); ++token)
    {
        TQString argument;
        for (uint i = 0; i < (*token).length(); )
        {
            if ((*token)[i] != '%')
            {
                argument += (*token)[i++];
                continue;
            }
            if (i + 1 >= (*token).length())
                return false;

            TQChar placeholder = (*token)[i + 1];
            i += 2;
            if (placeholder == '%')
                argument += '%';
            else if (placeholder == 'i')
            {
                argument += inputPath;
                hasInput = true;
            }
            else if (placeholder == 'u')
            {
                argument += inputUri;
                hasInput = true;
            }
            else if (placeholder == 'o')
            {
                argument += outputPath;
                hasOutput = true;
            }
            else if (placeholder == 's')
                argument += sizeString;
            else
                return false;
        }
        arguments.append(argument);
    }

    return hasInput && hasOutput && !arguments.isEmpty() &&
           !arguments.first().isEmpty();
}

}

ThumbnailerProcess::ThumbnailerProcess()
    : m_installedHandlers(installHandlers())
{
}

ThumbnailerProcess::~ThumbnailerProcess()
{
    restoreHandlers();
}

bool ThumbnailerProcess::create(const TQString &descriptorPath,
                                const TQString &mimeType,
                                const TQString &inputPath,
                                int width, int height, TQImage &image)
{
    if (!m_installedHandlers || descriptorPath.isEmpty() || inputPath.isEmpty())
        return false;

    TDEIO::ExternalThumbnailer descriptor;
    if (!TDEIO::ExternalThumbnailer::findByPath(descriptorPath, descriptor) ||
        !descriptor.mimeTypes().contains(mimeType) || descriptor.exec().stripWhiteSpace().isEmpty())
        return false;

    int parseError = KShell::NoError;
    TQStringList tokens = KShell::splitArgs(descriptor.exec(), KShell::AbortOnMeta,
                                           &parseError);
    if (parseError != KShell::NoError || tokens.isEmpty())
        return false;

    KTempFile output(TQString::fromLatin1("/tmp/tde-thumbnailer-"),
                     TQString::fromLatin1(".png"), 0600);
    output.setAutoDelete(true);
    if (output.status() != 0 || !output.close())
        return false;

    TQStringList arguments;
    if (!expandArguments(tokens, inputPath, output.name(), TQMAX(width, height), arguments))
        return false;

    TDEProcess process;
    process << arguments;
    if (!process.start(TDEProcess::OwnGroup, TDEProcess::NoCommunication))
        return false;

    activeProcessGroup = process.pid();
    if (cancellationReceived)
    {
        if (activeProcessGroup > 0)
            kill(-activeProcessGroup, alarmReceived ? SIGKILL : SIGTERM);
    }

    bool waited = process.wait(-1);
    if (!waited)
    {
        if (activeProcessGroup > 0)
            kill(-activeProcessGroup, SIGKILL);
        process.wait(-1);
    }

    bool cancelled = cancellationReceived || alarmReceived;
    if (cancelled && activeProcessGroup > 0)
        kill(-activeProcessGroup, SIGKILL);
    activeProcessGroup = 0;

    bool success = !cancelled && process.normalExit() && process.exitStatus() == 0;
    if (success)
    {
        TQImage result;
        if (!result.load(output.name(), "PNG") || result.isNull())
            success = false;
        else
            image = result;
    }

    return success;
}

bool ThumbnailerProcess::wasCancelled() const
{
    return cancellationReceived != 0;
}

bool ThumbnailerProcess::forcedShutdown() const
{
    return alarmReceived != 0;
}

void ThumbnailerProcess::finishForcedShutdown()
{
    if (alarmReceived)
        callPreviousHandler(previousAlarmAction, SIGALRM);
}
