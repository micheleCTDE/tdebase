/*
 * Copyright (c) 2026 Trinity Desktop Project
 * This file is released under the GNU General Public License version 2 or later.
 */
#include "ProcessTable.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>


#ifdef PROCESS_TABLE_TESTING
static long allocationFailureCountdown = -1;

void processTableTestFailAllocationAfter( long successfulAllocations )
{
  allocationFailureCountdown = successfulAllocations;
}

static int failTestAllocation( void )
{
  if ( allocationFailureCountdown < 0 )
    return 0;
  if ( allocationFailureCountdown == 0 ) {
    allocationFailureCountdown = -1;
    return 1;
  }
  --allocationFailureCountdown;
  return 0;
}

#define tableCalloc(count, size) \
  ( failTestAllocation() ? NULL : calloc( count, size ) )
#define tableRealloc(ptr, size) \
  ( failTestAllocation() ? NULL : realloc( ptr, size ) )
#else
#define tableCalloc(count, size) calloc( count, size )
#define tableRealloc(ptr, size) realloc( ptr, size )
#endif

enum { SLOT_EMPTY, SLOT_USED, SLOT_DELETED };

struct ProcessTableSlot {
  int pid;
  void *value;
  unsigned char state;
};

static size_t pidHash( int pid )
{
  uint32_t value = (uint32_t)pid;
  value ^= value >> 16;
  value *= UINT32_C(0x7feb352d);
  value ^= value >> 15;
  value *= UINT32_C(0x846ca68b);
  value ^= value >> 16;
  return (size_t)value;
}

/* Deleted slots remain in probe chains; rehash is what clears tombstones. */
static size_t findSlot( const ProcessTableSlot *slots, size_t capacity,
                        int pid )
{
  size_t index = pidHash( pid ) & ( capacity - 1 );
  size_t probes;

  for ( probes = 0; probes < capacity; ++probes ) {
    const ProcessTableSlot *slot = &slots[ index ];
    if ( slot->state == SLOT_EMPTY )
      return index;
    if ( slot->state == SLOT_USED && slot->pid == pid )
      return index;
    index = ( index + 1 ) & ( capacity - 1 );
  }
  return capacity;
}

static int rehash( ProcessTable *table, size_t capacity )
{
  ProcessTableSlot *slots;
  size_t i;

  if ( capacity > SIZE_MAX / sizeof( *slots ) )
    return -1;
  slots = (ProcessTableSlot*)tableCalloc( capacity, sizeof( *slots ) );
  if ( !slots )
    return -1;
  for ( i = 0; i < table->slotCapacity; ++i ) {
    ProcessTableSlot *old = &table->slots[ i ];
    size_t index;
    if ( old->state != SLOT_USED )
      continue;
    index = findSlot( slots, capacity, old->pid );
    if ( index == capacity ) {
      free( slots );
      return -1;
    }
    slots[ index ] = *old;
  }
  free( table->slots );
  table->slots = slots;
  table->slotCapacity = capacity;
  table->tombstones = 0;
  return 0;
}

static int ensureItemCapacity( ProcessTable *table )
{
  size_t capacity;
  ProcessTableItem *items;

  if ( table->count < table->capacity )
    return 0;
  capacity = table->capacity ? table->capacity * 2 : 16;
  if ( capacity < table->capacity || capacity > SIZE_MAX / sizeof( *items ) )
    return -1;
  items = (ProcessTableItem*)tableRealloc( table->items,
                                           capacity * sizeof( *items ) );
  if ( !items )
    return -1;
  table->items = items;
  table->capacity = capacity;
  return 0;
}

static int ensureSlotCapacity( ProcessTable *table )
{
  size_t capacity;
  size_t occupied = table->slotCount + table->tombstones;

  if ( table->slotCapacity && occupied + 1 <
       table->slotCapacity - table->slotCapacity / 3 )
    return 0;
  if ( !table->slotCapacity )
    capacity = 16;
  else if ( table->slotCount + 1 < table->slotCapacity / 2 )
    capacity = table->slotCapacity;
  else {
    if ( table->slotCapacity > SIZE_MAX / 2 )
      return -1;
    capacity = table->slotCapacity * 2;
  }
  return rehash( table, capacity );
}

void processTableInit( ProcessTable *table )
{
  memset( table, 0, sizeof( *table ) );
}

int processTableInsert( ProcessTable *table, int pid, void *value )
{
  size_t index;

  if ( !table || !value || pid <= 0 )
    return -1;
  if ( processTableFind( table, pid ) )
    return -2;
  if ( ensureItemCapacity( table ) != 0 || ensureSlotCapacity( table ) != 0 )
    return -1;
  index = findSlot( table->slots, table->slotCapacity, pid );
  if ( index == table->slotCapacity )
    return -1;
  table->slots[ index ].pid = pid;
  table->slots[ index ].value = value;
  table->slots[ index ].state = SLOT_USED;
  ++table->slotCount;
  table->items[ table->count ].pid = pid;
  table->items[ table->count ].value = value;
  ++table->count;
  table->needsSort = 1;
  return 0;
}

void *processTableFind( const ProcessTable *table, int pid )
{
  size_t index;
  if ( !table || !table->slotCapacity || pid <= 0 )
    return NULL;
  index = findSlot( table->slots, table->slotCapacity, pid );
  if ( index == table->slotCapacity ||
       table->slots[ index ].state != SLOT_USED )
    return NULL;
  return table->slots[ index ].value;
}

size_t processTableSize( const ProcessTable *table )
{
  return table ? table->count : 0;
}

void *processTableAt( const ProcessTable *table, size_t index )
{
  return table && index < table->count ? table->items[ index ].value : NULL;
}

static void removePid( ProcessTable *table, int pid )
{
  size_t index = findSlot( table->slots, table->slotCapacity, pid );
  if ( index < table->slotCapacity &&
       table->slots[ index ].state == SLOT_USED ) {
    table->slots[ index ].state = SLOT_DELETED;
    table->slots[ index ].value = NULL;
    --table->slotCount;
    ++table->tombstones;
  }
}

size_t processTablePrune( ProcessTable *table, ProcessTableKeepFunc keep,
                          ProcessTableDestroyFunc destroy, void *context )
{
  size_t readIndex;
  size_t writeIndex = 0;
  size_t removed = 0;

  if ( !table || !keep )
    return 0;
  for ( readIndex = 0; readIndex < table->count; ++readIndex ) {
    ProcessTableItem item = table->items[ readIndex ];
    if ( keep( item.value, context ) )
      table->items[ writeIndex++ ] = item;
    else {
      removePid( table, item.pid );
      if ( destroy )
        destroy( item.value, context );
      ++removed;
    }
  }
  table->count = writeIndex;
  return removed;
}

static int comparePid( const void *left, const void *right )
{
  const ProcessTableItem *a = (const ProcessTableItem*)left;
  const ProcessTableItem *b = (const ProcessTableItem*)right;
  return ( a->pid > b->pid ) - ( a->pid < b->pid );
}

void processTableSort( ProcessTable *table )
{
  if ( table && table->needsSort ) {
    qsort( table->items, table->count, sizeof( *table->items ), comparePid );
    table->needsSort = 0;
  }
}

void processTableDestroy( ProcessTable *table, ProcessTableDestroyFunc destroy,
                          void *context )
{
  size_t i;
  if ( !table )
    return;
  if ( destroy )
    for ( i = 0; i < table->count; ++i )
      destroy( table->items[ i ].value, context );
  free( table->items );
  free( table->slots );
  processTableInit( table );
}
