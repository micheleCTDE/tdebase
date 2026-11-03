/****************************************************************************
 * Konsole session state icon scale test
 *
 * Copyright (C) 2026 Trinity Desktop Project
 ****************************************************************************/

#include "../src/sessionicon_p.h"
#include <stdio.h>
#include <stdlib.h>
#include "hidpi_private_runner_guard.h"

int main(int argc, char **argv)
{
    if (!tdeHidpiPrivateRunnerIsActive()) {
        fprintf(stderr, "fixture must be launched by run-private-desktop\n");
        return 86;
    }
    TQApplication app(argc, argv);
    const int expected = argc > 1 ? atoi(argv[1]) : 16;
    TQPixmap source(32, 32);
    source.fill(TQt::red);

    const TQPixmap result = konsoleSessionStateIcon(source);
    if (result.size() != TQSize(expected, expected)) {
        fprintf(stderr, "session icon %dx%d, expected %dx%d\n",
                result.width(), result.height(), expected, expected);
        return 1;
    }

    printf("input=32x32 cap=%dx%d\n", result.width(), result.height());
    return 0;
}
