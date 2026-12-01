/* Copyright (c) 2026 Trinity Desktop Project
 * This file is released under the GNU General Public License version 2 or later.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *fixtureRoot;
static int procRootFd = -1;
static int pidByFd[65536];

static int numericPid(const char *text)
{
  const char *p;
  if (!text || !*text) return 0;
  for (p = text; *p; ++p)
    if (*p < '0' || *p > '9') return 0;
  return 1;
}

static int numericPidPrefix(const char *text, size_t length)
{
  size_t i;
  if (!text || length == 0) return 0;
  for (i = 0; i < length; ++i)
    if (text[i] < '0' || text[i] > '9') return 0;
  return 1;
}

static void initFixture(void)
{
  if (!fixtureRoot) fixtureRoot = getenv("KSG_PROC_FIXTURE");
}

static void mapPath(char *buffer, size_t size, const char *relative)
{
  snprintf(buffer, size, "%s/%s", fixtureRoot, relative);
}

DIR *opendir(const char *path)
{
  static DIR *(*real_opendir)(const char *);
  DIR *directory;
  initFixture();
  if (!real_opendir) real_opendir = dlsym(RTLD_NEXT, "opendir");
  directory = real_opendir(fixtureRoot && strcmp(path, "/proc") == 0
                           ? fixtureRoot : path);
  if (directory && fixtureRoot && strcmp(path, "/proc") == 0)
    procRootFd = dirfd(directory);
  return directory;
}

FILE *fopen(const char *path, const char *mode)
{
  static FILE *(*real_fopen)(const char *, const char *);
  char mapped[1024];
  const char *relative;
  initFixture();
  if (!real_fopen) real_fopen = dlsym(RTLD_NEXT, "fopen");
  if (fixtureRoot && strncmp(path, "/proc/", 6) == 0) {
    relative = path + 6;
    if (strpbrk(relative, "/") != NULL) {
      const char *slash = strchr(relative, '/');
      if (slash && numericPidPrefix(relative, (size_t)(slash - relative))) {
        mapPath(mapped, sizeof(mapped), relative);
        return real_fopen(mapped, mode);
      }
    }
  }
  return real_fopen(path, mode);
}

int openat(int dirfd, const char *path, int flags, ...)
{
  static int (*real_openat)(int, const char *, int, ...);
  char mapped[1024];
  char relative[512];
  mode_t mode = 0;
  va_list args;
  int hasMode = flags & O_CREAT;
  int result;
  initFixture();
  if (!real_openat) real_openat = dlsym(RTLD_NEXT, "openat");
  if (hasMode) {
    va_start(args, flags);
    mode = va_arg(args, mode_t);
    va_end(args);
  }
  if (fixtureRoot && dirfd == procRootFd && numericPid(path)) {
    mapPath(mapped, sizeof(mapped), path);
  } else if (fixtureRoot && dirfd >= 0 && dirfd < (int)(sizeof(pidByFd)/sizeof(pidByFd[0])) &&
             pidByFd[dirfd] > 0) {
    snprintf(relative, sizeof(relative), "%d/%s", pidByFd[dirfd], path);
    mapPath(mapped, sizeof(mapped), relative);
  } else {
    if (hasMode) return real_openat(dirfd, path, flags, mode);
    return real_openat(dirfd, path, flags);
  }
  if (hasMode) result = real_openat(AT_FDCWD, mapped, flags, mode);
  else result = real_openat(AT_FDCWD, mapped, flags);
  if (result >= 0 && dirfd == procRootFd && numericPid(path) &&
      (flags & O_DIRECTORY) && result < (int)(sizeof(pidByFd)/sizeof(pidByFd[0])))
    pidByFd[result] = atoi(path);
  return result;
}

int close(int fd)
{
  static int (*real_close)(int);
  int result;
  if (!real_close) real_close = dlsym(RTLD_NEXT, "close");
  result = real_close(fd);
  if (fd >= 0 && fd < (int)(sizeof(pidByFd)/sizeof(pidByFd[0])))
    pidByFd[fd] = 0;
  return result;
}
