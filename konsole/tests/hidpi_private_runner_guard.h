/* Copyright (C) 2026 Trinity Desktop Project */
#ifndef TDE_HIDPI_PRIVATE_RUNNER_GUARD_H
#define TDE_HIDPI_PRIVATE_RUNNER_GUARD_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline int tdeHidpiPrivateRunnerIsActive()
{
    const char *required = getenv("TDE_HIDPI_ISOLATION_REQUIRED");
    const char *token = getenv("TDE_HIDPI_ISOLATION_TOKEN");
    const char *proofPath = getenv("TDE_HIDPI_ISOLATION_PROOF");
    const char *display = getenv("DISPLAY");
    const char *authority = getenv("XAUTHORITY");
    const char *sessionRoot = getenv("TDE_HIDPI_SESSION_ROOT");
    const char *home = getenv("HOME");
    const char *tdehome = getenv("TDEHOME");
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    const char *dbus = getenv("DBUS_SESSION_BUS_ADDRESS");
    char proof[4096];
    FILE *file;
    size_t count;
    if (!required || strcmp(required, "1") || !token || !*token ||
        !proofPath || !display || !authority || !sessionRoot || !home ||
        !tdehome || !runtime || !dbus || getenv("SESSION_MANAGER") ||
        getenv("WAYLAND_DISPLAY") || (getenv("DCOPSERVER") && *getenv("DCOPSERVER")))
        return 0;
    if (strncmp(home, sessionRoot, strlen(sessionRoot)) ||
        strncmp(tdehome, sessionRoot, strlen(sessionRoot)) ||
        strncmp(runtime, sessionRoot, strlen(sessionRoot)))
        return 0;
    file = fopen(proofPath, "rb");
    if (!file) return 0;
    count = fread(proof, 1, sizeof(proof) - 1, file);
    fclose(file);
    proof[count] = '\0';
    return strstr(proof, token) && strstr(proof, display) &&
           strstr(proof, authority) && strstr(proof, sessionRoot);
}
#endif
