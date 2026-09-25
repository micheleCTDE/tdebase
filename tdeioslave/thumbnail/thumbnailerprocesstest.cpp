/*  This file is part of the TDE libraries
    Copyright (C) 2026 Sebastião Guerra <sebastiao.luiz.guerra@gmail.com>

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Library General Public
    License as published by the Free Software Foundation; either
    version 2 of the License, or (at your option) any later version.
*/

#include "thumbnailerprocess.h"

#include <tdeinstance.h>
#include <kshell.h>
#include <kurl.h>
#include <tdeio/externalthumbnailer.h>
#include <tqdir.h>
#include <tqfile.h>
#include <tqfileinfo.h>
#include <tqmemarray.h>
#include <tqtextstream.h>
#include <tqcstring.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int failures = 0;

static void check(bool condition, const char *message)
{
    if (!condition)
    {
        fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

static bool writeFile(const TQString &path, const TQString &contents)
{
    TQFile file(path);
    if (!file.open(IO_WriteOnly))
        return false;
    TQTextStream stream(&file);
    stream << contents;
    file.close();
    return true;
}

static TQString readText(const TQString &path)
{
    TQFile file(path);
    if (!file.open(IO_ReadOnly))
        return TQString::null;
    TQTextStream stream(&file);
    return stream.read();
}

static void removeTree(const TQString &path)
{
    TQDir dir(path);
    if (!dir.exists())
        return;
    TQStringList entries = dir.entryList(TQDir::Dirs | TQDir::Files | TQDir::Hidden);
    for (TQStringList::ConstIterator it = entries.begin(); it != entries.end(); ++it)
    {
        if (*it == "." || *it == "..")
            continue;
        TQString child = path + "/" + *it;
        if (TQFileInfo(child).isDir() && !TQFileInfo(child).isSymLink())
            removeTree(child);
        else
            TQFile::remove(child);
    }
    dir.rmdir(path);
}

static bool writeArgumentFile(const char *path, int argc, char **argv)
{
    int fd = open(path, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    if (fd < 0)
        return false;
    for (int i = 2; i < argc; ++i)
    {
        unsigned int length = strlen(argv[i]);
        if (write(fd, &length, sizeof(length)) != sizeof(length) ||
            write(fd, argv[i], length) != (ssize_t)length)
        {
            close(fd);
            return false;
        }
    }
    close(fd);
    return true;
}

static int fakeThumbnailer(int argc, char **argv)
{
    const char *capture = getenv("TDE_THUMBNAILER_CAPTURE");
    if (!capture || !writeArgumentFile(capture, argc, argv))
        return 91;

    const char *mode = getenv("TDE_THUMBNAILER_MODE");
    const char *pidFile = getenv("TDE_THUMBNAILER_PID_FILE");
    const char *childPidFile = getenv("TDE_THUMBNAILER_CHILD_PID_FILE");
    TQString outputPath;
    for (int i = 2; i < argc; ++i)
        if (!strncmp(argv[i], "--output=", 9))
            outputPath = TQString::fromLocal8Bit(argv[i] + 9);

    if (mode && (!strcmp(mode, "wait") || !strcmp(mode, "ignore-term")))
    {
        if (!strcmp(mode, "ignore-term"))
            signal(SIGTERM, SIG_IGN);
        pid_t child = fork();
        if (child == 0)
        {
            if (childPidFile)
            {
                FILE *file = fopen(childPidFile, "w");
                if (file)
                {
                    fprintf(file, "%ld\n", (long)getpid());
                    fclose(file);
                }
            }
            for (;;)
                pause();
        }
        if (child < 0)
            return 92;
        if (pidFile)
        {
            FILE *file = fopen(pidFile, "w");
            if (file)
            {
                fprintf(file, "%ld\n", (long)getpid());
                fclose(file);
            }
        }
        for (;;)
            pause();
    }
    if (mode && !strcmp(mode, "nonzero"))
        return 7;
    if (mode && !strcmp(mode, "signal"))
    {
        raise(SIGTERM);
        return 93;
    }
    if (!outputPath.isEmpty())
    {
        if (mode && !strcmp(mode, "missing"))
            return 0;
        if (mode && !strcmp(mode, "malformed"))
            return writeFile(outputPath, "not an image") ? 0 : 94;
        TQImage image(3, 2, 32);
        image.fill(0xff4080c0);
        if (mode && !strcmp(mode, "bmp"))
            return image.save(outputPath, "BMP") ? 0 : 95;
        return image.save(outputPath, "PNG") ? 0 : 96;
    }
    return 0;
}

static bool readArguments(const TQString &path, TQStringList &arguments)
{
    TQFile file(path);
    if (!file.open(IO_ReadOnly))
        return false;
    while (!file.atEnd())
    {
        unsigned int length = 0;
        if (file.readBlock((char *)&length, sizeof(length)) != sizeof(length))
            return false;
        TQByteArray bytes(length + 1);
        if (file.readBlock(bytes.data(), length) != (int)length)
            return false;
        bytes[length] = '\0';
        arguments.append(TQString::fromLocal8Bit(bytes.data()));
    }
    return true;
}

static bool awaitFile(const TQString &path, int timeoutMs)
{
    for (int elapsed = 0; elapsed < timeoutMs; elapsed += 10)
    {
        if (TQFileInfo(path).exists())
            return true;
        usleep(10000);
    }
    return false;
}

static bool processIsGone(pid_t pid)
{
    if (kill(pid, 0) == -1 && errno == ESRCH)
        return true;
#ifdef __linux__
    TQString statPath = TQString::fromLatin1("/proc/%1/stat").arg((long)pid);
    TQString stat = readText(statPath);
    int closeParen = stat.findRev(')');
    if (closeParen >= 0 && stat.mid(closeParen + 2, 1) == "Z")
        return true;
#endif
    return false;
}

static bool awaitGone(pid_t pid, int timeoutMs)
{
    for (int elapsed = 0; elapsed < timeoutMs; elapsed += 20)
    {
        if (processIsGone(pid))
            return true;
        usleep(20000);
    }
    return processIsGone(pid);
}

static TQString makeDescriptor(const TQString &binary, const TQString &exec,
                              const TQString &tryExec = TQString::null,
                              const TQString &mime = "application/x-thumbnailer-test")
{
    TQString contents = "[Thumbnailer Entry]\nTryExec=" +
        (tryExec.isNull() ? binary : tryExec) + "\nExec=" + exec +
        "\nMimeType=" + mime + ";\n";
    return contents;
}

static bool runDescriptor(const TQString &descriptor, const TQString &mime,
                          const TQString &input, int width, int height,
                          TQImage &image, bool *cancelled = 0)
{
    ThumbnailerProcess process;
    bool success = process.create(descriptor, mime, input, width, height, image);
    if (cancelled)
        *cancelled = process.wasCancelled();
    if (process.forcedShutdown())
        process.finishForcedShutdown();
    return success;
}

static bool runCancellationCase(const TQString &testExecutable,
                                const TQString &descriptorPath,
                                const TQString &inputPath,
                                const TQString &mode,
                                const TQString &pidFile,
                                const TQString &childPidFile,
                                int timeoutSeconds)
{
    TQCString modeBytes = mode.local8Bit();
    TQCString pidFileBytes = pidFile.local8Bit();
    TQCString childPidFileBytes = childPidFile.local8Bit();
    TQCString executableBytes = testExecutable.local8Bit();
    TQCString descriptorBytes = descriptorPath.local8Bit();
    TQCString inputBytes = inputPath.local8Bit();
    setenv("TDE_THUMBNAILER_MODE", modeBytes.data(), 1);
    setenv("TDE_THUMBNAILER_PID_FILE", pidFileBytes.data(), 1);
    setenv("TDE_THUMBNAILER_CHILD_PID_FILE", childPidFileBytes.data(), 1);
    pid_t worker = fork();
    if (worker == 0)
    {
        execl(executableBytes.data(), executableBytes.data(), "--runner",
              descriptorBytes.data(), inputBytes.data(), (char *)0);
        _exit(127);
    }
    if (worker < 0)
        return false;

    if (!awaitFile(pidFile, 5000) || !awaitFile(childPidFile, 5000))
    {
        int status = 0;
        pid_t result = waitpid(worker, &status, WNOHANG);
        fprintf(stderr, "FAIL: cancellation fixture did not report both process IDs (mode=%s workerResult=%ld status=%d)\n",
                mode.latin1(), (long)result, status);
        kill(worker, SIGKILL);
        waitpid(worker, 0, 0);
        return false;
    }
    pid_t thumbnailerPid = (pid_t)atol(readText(pidFile).local8Bit());
    pid_t descendantPid = (pid_t)atol(readText(childPidFile).local8Bit());
    kill(worker, SIGTERM);

    int status = 0;
    bool exited = false;
    for (int elapsed = 0; elapsed < timeoutSeconds * 100; ++elapsed)
    {
        pid_t result = waitpid(worker, &status, WNOHANG);
        if (result == worker)
        {
            exited = true;
            break;
        }
        usleep(10000);
    }
    if (!exited)
    {
        kill(worker, SIGKILL);
        waitpid(worker, &status, 0);
    }
    bool thumbnailerGone = awaitGone(thumbnailerPid, 3000);
    bool descendantGone = awaitGone(descendantPid, 3000);
    if (!exited || !WIFEXITED(status) || !thumbnailerGone || !descendantGone)
        fprintf(stderr, "FAIL: cancellation mode=%s workerExited=%d status=%d thumbGone=%d descendantGone=%d pids=%ld,%ld\n",
                mode.local8Bit(), exited, status, thumbnailerGone,
                descendantGone, (long)thumbnailerPid, (long)descendantPid);
    return exited && WIFEXITED(status) && thumbnailerGone && descendantGone;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--helper"))
        return fakeThumbnailer(argc, argv);

    if (argc == 4 && !strcmp(argv[1], "--runner"))
    {
        TDEInstance instance("thumbnailerprocessworker");
        TQImage image;
        ThumbnailerProcess process;
        bool created = process.create(TQString::fromLocal8Bit(argv[2]),
                                      "application/x-thumbnailer-test",
                                      TQString::fromLocal8Bit(argv[3]), 96, 64, image);
        if (process.forcedShutdown())
            process.finishForcedShutdown();
        return process.wasCancelled() ? 0 : (created ? 0 : 1);
    }

    char tempTemplate[] = "/tmp/tde-thumbnailer-process-XXXXXX";
    char *temp = mkdtemp(tempTemplate);
    if (!temp)
    {
        perror("mkdtemp");
        return 1;
    }

    TQString root = TQString::fromLocal8Bit(temp);
    TQString home = root + "/home";
    TQString dataHome = root + "/data home";
    TQString thumbnailers = dataHome + "/thumbnailers";
    TQString input = root + "/input with spaces/$semi;quote'file";
    TQString descriptorPath = thumbnailers + "/test.thumbnailer";
    TQString capture = root + "/argv.bin";
    TQString executable = TQFileInfo(TQString::fromLocal8Bit(argv[0])).absFilePath();
    TQStringList executableArgument;
    executableArgument.append(executable);
    TQString quotedExecutable = KShell::joinArgs(executableArgument);

    TQDir().mkdir(home);
    TQDir().mkdir(dataHome);
    TQDir().mkdir(thumbnailers);
    TQDir().mkdir(root + "/input with spaces");
    writeFile(input, "input");
    setenv("HOME", home.local8Bit(), 1);
    setenv("XDG_DATA_HOME", dataHome.local8Bit(), 1);
    setenv("XDG_DATA_DIRS", (root + "/system").local8Bit(), 1);
    setenv("PATH", "/usr/bin:/bin", 1);
    setenv("TDE_THUMBNAILER_CAPTURE", capture.local8Bit(), 1);
    unsetenv("TDE_THUMBNAILER_MODE");
    unsetenv("TDE_THUMBNAILER_PID_FILE");
    unsetenv("TDE_THUMBNAILER_CHILD_PID_FILE");
    TDEInstance instance("thumbnailerprocesstest");

    TQString exec = quotedExecutable + " --helper \"%i|%u\" --input=%i --output=%o --size=%s literal=%%";
    check(writeFile(descriptorPath, makeDescriptor(executable, exec)),
          "write valid descriptor");
    TQImage image;
    check(runDescriptor(descriptorPath, "application/x-thumbnailer-test",
                        input, 96, 64, image), "valid PNG thumbnailer succeeds");
    check(!image.isNull() && image.width() == 3 && image.height() == 2,
          "valid PNG is decoded for the existing image path");

    TQStringList captured;
    check(readArguments(capture, captured), "fake thumbnailer recorded argv boundaries");
    check(captured.count() == 5, "expected argv items are preserved");
    check(captured[0] == input + "|" + KURL::fromPathOrURL(input).url(),
          "%i and escaped %u expand inside one argument");
    check(captured[1] == "--input=" + input, "--input=%i remains one literal argv item");
    check(captured[2].startsWith("--output=/tmp/tde-thumbnailer-") &&
          captured[2].endsWith(".png"), "%o is a unique PNG temporary path");
    check(captured[3] == "--size=96", "%s uses the maximum requested dimension");
    check(captured[4] == "literal=%", "%% expands to one literal percent");
    check(TQFileInfo(captured[2].mid(9)).exists() == false,
          "temporary output is removed after successful generation");

    const char *badTemplates[] = {
        "--helper %i %o %X", "--helper %i %o %", "--helper %o",
        "--helper %i", "--helper %i %o ; touch /tmp/unsafe",
        "--helper %i %o | touch /tmp/unsafe"
    };
    for (unsigned int i = 0; i < sizeof(badTemplates) / sizeof(badTemplates[0]); ++i)
    {
        TQString badExec = quotedExecutable + " " + badTemplates[i];
        writeFile(descriptorPath, makeDescriptor(executable, badExec));
        image = TQImage();
        check(!runDescriptor(descriptorPath, "application/x-thumbnailer-test",
                             input, 96, 64, image), "invalid placeholder or shell syntax is rejected");
    }

    const char *modes[] = { "nonzero", "signal", "missing", "malformed", "bmp" };
    for (unsigned int i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i)
    {
        setenv("TDE_THUMBNAILER_MODE", modes[i], 1);
        writeFile(descriptorPath, makeDescriptor(executable,
            quotedExecutable + " --helper --output=%o %i"));
        image = TQImage();
        check(!runDescriptor(descriptorPath, "application/x-thumbnailer-test",
                             input, 96, 64, image), "child failure or non-PNG output is rejected");
    }
    unsetenv("TDE_THUMBNAILER_MODE");

    writeFile(descriptorPath, makeDescriptor(executable,
        quotedExecutable + " --helper --output=%o %i", executable,
        "application/x-thumbnailer-test"));
    TDEIO::ExternalThumbnailer discovered;
    check(TDEIO::ExternalThumbnailer::findByPath(descriptorPath, discovered),
          "descriptor is discoverable before revalidation test");
    TQString missingTryExec = root + "/removed-thumbnailer";
    TQFile::remove(missingTryExec);
    writeFile(descriptorPath, makeDescriptor(executable,
        quotedExecutable + " --helper --output=%o %i", missingTryExec));
    image = TQImage();
    check(!runDescriptor(descriptorPath, "application/x-thumbnailer-test",
                         input, 96, 64, image), "TryExec is revalidated before execution");

    writeFile(descriptorPath, makeDescriptor(executable,
        quotedExecutable + " --helper --output=%o %i", executable,
        "application/x-changed-mime"));
    check(!runDescriptor(descriptorPath, "application/x-thumbnailer-test",
                         input, 96, 64, image), "changed MIME claim is rejected");
    check(!runDescriptor(root + "/outside.thumbnailer", "application/x-thumbnailer-test",
                         input, 96, 64, image), "untrusted descriptor path is rejected");

    writeFile(descriptorPath, makeDescriptor(executable,
        quotedExecutable + " --helper --output=%o %i"));
    TQString pidFile = root + "/thumbnailer.pid";
    TQString childPidFile = root + "/descendant.pid";
    check(runCancellationCase(executable, descriptorPath, input, "wait",
                              pidFile, childPidFile, 8),
          "SIGTERM cancellation terminates the thumbnailer process group");

    TQFile::remove(pidFile);
    TQFile::remove(childPidFile);
    check(runCancellationCase(executable, descriptorPath, input, "ignore-term",
                              pidFile, childPidFile, 12),
          "SIGKILL escalation terminates a SIGTERM-ignoring process group");

    removeTree(root);
    if (failures)
        fprintf(stderr, "%d thumbnailer process test(s) failed\n", failures);
    else
        fprintf(stdout, "Thumbnailer process tests passed\n");
    return failures ? 1 : 0;
}
