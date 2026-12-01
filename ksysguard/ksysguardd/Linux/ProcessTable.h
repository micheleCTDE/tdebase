/*
 * Copyright (c) 2026 Trinity Desktop Project
 * This file is released under the GNU General Public License version 2 or later.
 */
#ifndef KSYSGUARDD_LINUX_PROCESSTABLE_H
#define KSYSGUARDD_LINUX_PROCESSTABLE_H

#include <stddef.h>

typedef struct ProcessTableItem {
  int pid;
  void *value;
} ProcessTableItem;

typedef struct ProcessTableSlot ProcessTableSlot;

typedef struct ProcessTable {
  ProcessTableItem *items;
  size_t count;
  size_t capacity;
  ProcessTableSlot *slots;
  size_t slotCount;
  size_t slotCapacity;
  size_t tombstones;
  int needsSort;
} ProcessTable;

typedef int (*ProcessTableKeepFunc)( void *value, void *context );
typedef void (*ProcessTableDestroyFunc)( void *value, void *context );

void processTableInit( ProcessTable *table );
int processTableInsert( ProcessTable *table, int pid, void *value );
void *processTableFind( const ProcessTable *table, int pid );
size_t processTableSize( const ProcessTable *table );
void *processTableAt( const ProcessTable *table, size_t index );
size_t processTablePrune( ProcessTable *table, ProcessTableKeepFunc keep,
                          ProcessTableDestroyFunc destroy, void *context );
void processTableSort( ProcessTable *table );
void processTableDestroy( ProcessTable *table, ProcessTableDestroyFunc destroy,
                          void *context );

#endif
