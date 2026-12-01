/*
 * Copyright (c) 2026 Trinity Desktop Project
 * This file is released under the GNU General Public License version 2 or later.
 */
#include "ProcessTable.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

extern void processTableTestFailAllocationAfter( long successfulAllocations );

#define RECORDS 10000

typedef struct Record {
  int pid;
} Record;

static int failures;
static size_t destroyed;

static void check( int condition, const char *description )
{
  if ( !condition ) {
    fprintf( stderr, "FAIL: %s\n", description );
    ++failures;
  }
}

static int keepModulo( void *value, void *context )
{
  Record *record = (Record*)value;
  int modulo = *(int*)context;
  return record->pid % modulo != 0;
}

static int keepNothing( void *value, void *context )
{
  (void)value;
  (void)context;
  return 0;
}

static void destroyRecord( void *value, void *context )
{
  (void)context;
  ++destroyed;
  free( value );
}

static unsigned int nextRandom( unsigned int *state )
{
  *state = *state * 1664525U + 1013904223U;
  return *state;
}

static uint32_t testHash( int pid )
{
  uint32_t value = (uint32_t)pid;
  value ^= value >> 16;
  value *= UINT32_C(0x7feb352d);
  value ^= value >> 15;
  value *= UINT32_C(0x846ca68b);
  value ^= value >> 16;
  return value;
}

static int keepExcept( void *value, void *context )
{
  return ((Record*)value)->pid != *(int*)context;
}

static void testAdversarialKeysAndTombstones( void )
{
  ProcessTable table;
  Record records[ 96 ];
  int pids[ 64 ];
  int found = 0;
  int candidate;
  int i;
  Record low = { 1 };
  Record high = { INT_MAX };
  Record replacement = { 17 };

  /* Select PIDs sharing the same initial bucket at capacity 256. */
  for ( candidate = 1; candidate < INT_MAX && found < 64; ++candidate ) {
    if ( ( testHash( candidate ) & 255U ) == 37U )
      pids[ found++ ] = candidate;
  }
  check( found == 64, "deterministic collision key generation completes" );

  processTableInit( &table );
  check( processTableInsert( &table, low.pid, &low ) == 0,
         "lowest positive PID is accepted" );
  check( processTableInsert( &table, high.pid, &high ) == 0,
         "largest signed PID is accepted" );
  for ( i = 0; i < found; ++i ) {
    records[ i ].pid = pids[ i ];
    check( processTableInsert( &table, pids[ i ], &records[ i ] ) == 0,
           "colliding PIDs insert without loss" );
  }
  for ( i = 0; i < found; ++i )
    check( processTableFind( &table, pids[ i ] ) == &records[ i ],
           "colliding PIDs remain individually searchable" );
  check( processTableFind( &table, 2 ) == NULL,
         "absent PID in a collision cluster is not returned" );

  processTablePrune( &table, keepExcept, NULL, &pids[ 10 ] );
  check( processTableFind( &table, pids[ 10 ] ) == NULL,
         "deletion creates a searchable tombstone" );
  check( table.tombstones == 1,
         "deletion retains one tombstone until rehash" );
  replacement.pid = pids[ 10 ];
  check( processTableInsert( &table, replacement.pid, &replacement ) == 0,
         "deleted PID can be reinserted" );
  check( table.tombstones == 1,
         "reinsertion uses an empty slot and retains the old tombstone" );
  check( processTableFind( &table, replacement.pid ) == &replacement,
         "reinsertion reuses the deleted identity" );
  processTableSort( &table );
  for ( i = 1; i < (int)processTableSize( &table ); ++i )
    check( ((Record*)processTableAt( &table, (size_t)(i - 1)))->pid <
           ((Record*)processTableAt( &table, (size_t)i))->pid,
           "sorting preserves strict unique PID order" );
  check( processTableAt( &table, processTableSize( &table ) ) == NULL,
         "out-of-range vector access returns NULL" );
  processTableDestroy( &table, NULL, NULL );
}

static void testVectorGrowthFailure( void )
{
  ProcessTable table;
  Record records[ 17 ];
  int i;

  processTableInit( &table );
  for ( i = 0; i < 16; ++i ) {
    records[ i ].pid = i + 1;
    check( processTableInsert( &table, records[ i ].pid, &records[ i ] ) == 0,
           "initial vector fills" );
  }
  records[ 16 ].pid = 17;
  processTableTestFailAllocationAfter( 0 );
  check( processTableInsert( &table, 17, &records[ 16 ] ) == -1,
         "vector realloc failure is returned" );
  check( processTableSize( &table ) == 16 && processTableFind( &table, 17 ) == NULL,
         "vector realloc failure leaves index and records consistent" );
  processTableTestFailAllocationAfter( -1 );
  check( processTableInsert( &table, 17, &records[ 16 ] ) == 0,
         "vector growth succeeds after injected failure" );
  processTableDestroy( &table, NULL, NULL );
}

static void testVectorCapacityOverflow( void )
{
  ProcessTable table;
  Record value = { 31 };

  processTableInit( &table );
  table.count = table.capacity = SIZE_MAX / 2 + 1;
  check( processTableInsert( &table, value.pid, &value ) == -1,
         "vector capacity doubling overflow is rejected" );
  processTableInit( &table );

  table.count = table.capacity = SIZE_MAX / 4 + 1;
  check( processTableInsert( &table, value.pid, &value ) == -1,
         "vector byte-size overflow is rejected" );
  processTableInit( &table );
}

static void testAllocationFailures( void )
{
  ProcessTable table;
  Record *first = (Record*)malloc( sizeof( *first ) );
  Record second = { 29 };
  int i;

  if ( !first ) {
    ++failures;
    return;
  }
  first->pid = 17;
  processTableInit( &table );
  processTableTestFailAllocationAfter( 0 );
  check( processTableInsert( &table, first->pid, first ) == -1,
         "initial vector allocation failure is returned" );
  check( processTableSize( &table ) == 0 &&
         processTableFind( &table, first->pid ) == NULL,
         "vector allocation failure leaves an empty table" );

  processTableTestFailAllocationAfter( 1 );
  check( processTableInsert( &table, first->pid, first ) == -1,
         "initial hash allocation failure is returned" );
  check( processTableSize( &table ) == 0 &&
         processTableFind( &table, first->pid ) == NULL,
         "hash allocation failure leaves table contents unchanged" );
  check( processTableInsert( &table, first->pid, first ) == 0,
         "insert succeeds after allocation failure is disabled" );

  for ( i = 0; i < 20; ++i ) {
    Record *record = (Record*)malloc( sizeof( *record ) );
    record->pid = 100 + i;
    check( processTableInsert( &table, record->pid, record ) == 0,
           "table grows through the first hash expansion" );
  }
  processTableTestFailAllocationAfter( 0 );
  check( processTableInsert( &table, second.pid, &second ) == -1,
         "hash reallocation failure is returned" );
  check( processTableFind( &table, first->pid ) == first &&
         processTableSize( &table ) == 21,
         "hash reallocation failure preserves all existing entries" );
  processTableTestFailAllocationAfter( -1 );
  processTableDestroy( &table, destroyRecord, NULL );
}

int main( void )
{
  ProcessTable table;
  Record **records = (Record**)calloc( RECORDS, sizeof( *records ) );
  int order[ RECORDS ];
  unsigned int randomState = 0x4b535347U;
  int i;
  int removedEvery = 10;
  size_t expected;

  if ( !records )
    return 2;
  for ( i = 0; i < RECORDS; ++i )
    order[ i ] = i;
  for ( i = RECORDS - 1; i > 0; --i ) {
    int other = (int)(nextRandom( &randomState ) % (unsigned int)( i + 1 ));
    int tmp = order[ i ];
    order[ i ] = order[ other ];
    order[ other ] = tmp;
  }
  processTableInit( &table );
  for ( i = 0; i < RECORDS; ++i ) {
    int source = order[ i ];
    int pid = 1000 + source;
    records[source] = (Record*)malloc( sizeof( **records ) );
    if ( !records[source] ) {
      fprintf( stderr, "allocation failed in test setup\n" );
      return 2;
    }
    records[source]->pid = pid;
    check( processTableInsert( &table, pid, records[source] ) == 0,
           "randomized unique PID inserts" );
  }
  check( processTableSize( &table ) == RECORDS,
         "all inserted PIDs are represented" );
  for ( i = 0; i < RECORDS; ++i )
    check( processTableFind( &table, records[i]->pid ) == records[i],
           "PID index returns the exact process object" );
  check( processTableInsert( &table, records[0]->pid, records[0] ) == -2,
         "duplicate PID is rejected" );
  processTableSort( &table );
  for ( i = 0; i < RECORDS; ++i )
    check( ((Record*)processTableAt( &table, (size_t)i ))->pid == 1000 + i,
           "sorted output is ascending by PID" );

  expected = processTablePrune( &table, keepModulo, destroyRecord,
                                &removedEvery );
  check( expected == 1000 && processTableSize( &table ) == RECORDS - 1000,
         "10 percent churn compacts the vector and removes matching PIDs" );
  for ( i = 0; i < RECORDS; ++i )
    check( (processTableFind( &table, 1000 + i ) != NULL) ==
           (((1000 + i) % removedEvery) != 0),
           "hash index agrees with the compacted exact PID set" );

  for ( i = 0; i < 1000; ++i ) {
    Record *record = (Record*)malloc( sizeof( *record ) );
    if ( !record )
      return 2;
    record->pid = 20000 + i;
    check( processTableInsert( &table, record->pid, record ) == 0,
           "new PIDs insert after churn" );
  }
  processTableSort( &table );
  check( processTableSize( &table ) == RECORDS,
         "reinsertion restores the population size" );
  processTablePrune( &table, keepNothing, destroyRecord, NULL );
  check( processTableSize( &table ) == 0,
         "remove-all churn leaves an empty process table" );
  check( destroyed == 11000,
         "removed process objects are destroyed exactly once" );
  processTableDestroy( &table, NULL, NULL );
  free( records );

  testAllocationFailures();
  testAdversarialKeysAndTombstones();
  testVectorGrowthFailure();
  testVectorCapacityOverflow();
  if ( failures )
    return 1;
  puts( "PASS process table insertion, identity lookup, sorting, churn, removal, allocation failure, and capacity overflow" );
  return 0;
}
