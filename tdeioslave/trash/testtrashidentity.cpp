/* This file is part of the TDE project
   Copyright (C) 2026 Trinity Desktop Project

   This library is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public
   License as published by the Free Software Foundation; either
   version 2 of the License, or (at your option) any later version.
*/

#include "trashimpl.h"

#include <tdeapplication.h>
#include <tdecmdlineargs.h>
#include <tdeio/job.h>
#include <tdeio/jobclasses.h>
#include <tdeio/netaccess.h>
#include <kurl.h>

#include <tqdatastream.h>
#include <tqdir.h>
#include <tqfile.h>
#include <tqtextstream.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <signal.h>
#include <unistd.h>
#include <limits.h>

static bool writeFile( const TQString& path, const char* contents )
{
    TQFile file( path );
    if ( !file.open( IO_WriteOnly ) )
        return false;
    file.writeBlock( contents, strlen( contents ) );
    file.close();
    return true;
}

static bool createOwnedDirectory( const TQString& path )
{
    struct stat st;
    if ( ::mkdir( TQFile::encodeName( path ), 0700 ) != 0 ||
         ::lstat( TQFile::encodeName( path ), &st ) != 0 || !S_ISDIR( st.st_mode ) ||
         S_ISLNK( st.st_mode ) || st.st_uid != getuid() || (st.st_mode & 0022) )
        return false;
    return true;
}

static bool ownedDirectoryWithoutSymlinks( const TQString& path, bool requireWritable )
{
    struct stat st;
    return ::lstat( TQFile::encodeName( path ), &st ) == 0 && S_ISDIR( st.st_mode ) &&
           !S_ISLNK( st.st_mode ) && st.st_uid == getuid() && !(st.st_mode & 0022) &&
           (!requireWritable || ::access( TQFile::encodeName( path ), W_OK | X_OK ) == 0);
}

static bool createExclusiveCrossFilesystemFixture( const TQString& parent,
                                                    const TQString& name,
                                                    TQString& fixture )
{
    char resolvedParent[PATH_MAX];
    if ( name.isEmpty() || name.contains( '/' ) || name == "." || name == ".." ||
         !ownedDirectoryWithoutSymlinks( parent, true ) ||
         !::realpath( TQFile::encodeName( parent ), resolvedParent ) ||
         TQString::fromLocal8Bit( resolvedParent ) != parent )
        return false;
    fixture = parent + "/" + name;
    if ( !createOwnedDirectory( fixture ) ) {
        fixture = TQString::null;
        return false;
    }
    return true;
}

static bool createIdentityTestFixture( TQString& xdg, TQString& sourceDir )
{
    if ( getenv( "TDE_TRASH_TEST_XDG" ) ) {
        fprintf( stderr, "refusing a caller-supplied Trash root in the permanent identity test\n" );
        return false;
    }
    const TQString home = TQDir::homeDirPath();
    const TQString cache = home + "/.cache";
    struct stat cacheStat;
    if ( ::lstat( TQFile::encodeName( cache ), &cacheStat ) != 0 ) {
        if ( errno != ENOENT || ::mkdir( TQFile::encodeName( cache ), 0700 ) != 0 )
            return false;
    } else if ( !S_ISDIR( cacheStat.st_mode ) || S_ISLNK( cacheStat.st_mode ) ||
                cacheStat.st_uid != getuid() || (cacheStat.st_mode & 0022) ) {
        return false;
    }

    const TQString root = cache + "/tde-trash-operation-identity";
    struct stat rootStat;
    if ( ::lstat( TQFile::encodeName( root ), &rootStat ) != 0 ) {
        if ( errno != ENOENT || ::mkdir( TQFile::encodeName( root ), 0700 ) != 0 )
            return false;
    } else if ( !S_ISDIR( rootStat.st_mode ) || S_ISLNK( rootStat.st_mode ) ||
                rootStat.st_uid != getuid() || (rootStat.st_mode & 0022) ) {
        return false;
    }

    const TQString base = root + TQString( "/run-%1" ).arg( (long)getpid() );
    if ( !createOwnedDirectory( base ) )
        return false;
    xdg = base + "/xdg";
    sourceDir = base + "/source";
    if ( !createOwnedDirectory( xdg ) || !createOwnedDirectory( sourceDir ) )
        return false;
    struct stat unexpectedTrash;
    if ( ::lstat( TQFile::encodeName( xdg + "/Trash" ), &unexpectedTrash ) == 0 || errno != ENOENT )
        return false;
    static const char fixtureMarker[] = "TDE-TRASH-TEST-FIXTURE-v1\n";
    const TQCString markerPath = TQFile::encodeName( xdg + "/.tde-trash-test-fixture" );
    const int markerFd = ::open( markerPath, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600 );
    if ( markerFd < 0 )
        return false;
    const ssize_t markerLength = ::write( markerFd, fixtureMarker, sizeof( fixtureMarker ) - 1 );
    const bool markerOK = markerLength == (ssize_t)(sizeof( fixtureMarker ) - 1 ) && ::fsync( markerFd ) == 0;
    ::close( markerFd );
    if ( !markerOK )
        return false;
    setenv( "XDG_DATA_HOME", TQFile::encodeName( xdg ).data(), 1 );
    setenv( "TDE_TRASH_TEST_XDG", TQFile::encodeName( xdg ).data(), 1 );
    setenv( "TDE_FORK_SLAVES", "yes", 1 );
    return true;
}

static bool validateClientTrashFixture()
{
    const char* xdgEnvironment = getenv( "TDE_TRASH_TEST_XDG" );
    if ( !xdgEnvironment || xdgEnvironment[0] != '/' ||
         !getenv( "TDE_TRASH_TEST_ISOLATED" ) || strcmp( getenv( "TDE_TRASH_TEST_ISOLATED" ), "1" ) != 0 )
        return false;
    const TQString xdg = TQString::fromLocal8Bit( xdgEnvironment );
    if ( !ownedDirectoryWithoutSymlinks( xdg, true ) )
        return false;
    const TQCString markerPath = TQFile::encodeName( xdg + "/.tde-trash-test-fixture" );
    const int fd = ::open( markerPath, O_RDONLY | O_NOFOLLOW );
    if ( fd < 0 )
        return false;
    struct stat st;
    char marker[64] = {0};
    const ssize_t amount = ::read( fd, marker, sizeof( marker ) - 1 );
    const bool valid = ::fstat( fd, &st ) == 0 && S_ISREG( st.st_mode ) && st.st_uid == getuid() &&
                       !(st.st_mode & 0077) && amount == 26 &&
                       strcmp( marker, "TDE-TRASH-TEST-FIXTURE-v1\n" ) == 0;
    ::close( fd );
    if ( !valid )
        return false;
    const char* children[] = { "Trash", "Trash/files", "Trash/info" };
    for ( unsigned int i = 0; i < sizeof( children ) / sizeof( children[0] ); ++i ) {
        const char* child = children[i];
        const TQString path = xdg + "/" + child;
        struct stat childStat;
        if ( ::lstat( TQFile::encodeName( path ), &childStat ) != 0 ) {
            if ( errno == ENOENT ) continue;
            return false;
        }
        if ( !S_ISDIR( childStat.st_mode ) || S_ISLNK( childStat.st_mode ) ||
             childStat.st_uid != getuid() || (childStat.st_mode & 0022) )
            return false;
    }
    return true;
}

static bool validateIdentityTrashFixture( const TQString& xdg, TrashImpl& impl )
{
    const TrashImpl::TrashDirMap roots = impl.trashDirectories();
    if ( roots.find( 0 ) == roots.end() || roots[0] != xdg + "/Trash" )
        return false;
    return ownedDirectoryWithoutSymlinks( xdg, true ) &&
           ownedDirectoryWithoutSymlinks( xdg + "/Trash", true ) &&
           ownedDirectoryWithoutSymlinks( xdg + "/Trash/files", true ) &&
           ownedDirectoryWithoutSymlinks( xdg + "/Trash/info", true );
}

static bool writeLargeFile( const TQString& path, size_t size )
{
    TQFile file( path );
    if ( !file.open( IO_WriteOnly ) )
        return false;
    char buffer[65536];
    memset( buffer, 'X', sizeof(buffer) );
    size_t remaining = size;
    while ( remaining > 0 ) {
        const size_t chunk = remaining < sizeof(buffer) ? remaining : sizeof(buffer);
        if ( file.writeBlock( buffer, chunk ) != (TQ_LONG)chunk ) {
            file.close();
            return false;
        }
        remaining -= chunk;
    }
    file.close();
    return true;
}

static TQString readFile( const TQString& path )
{
    TQFile file( path );
    if ( !file.open( IO_ReadOnly ) )
        return TQString::null;
    TQTextStream stream( &file );
    return stream.read();
}

static TQString selectedIdentity( const KURL& url )
{
    TDEIO::UDSEntry entry;
    if ( !TDEIO::NetAccess::stat( url, entry, 0 ) )
        return TQString::null;
    unsigned int extra = 0;
    for ( TDEIO::UDSEntry::ConstIterator it = entry.begin(); it != entry.end(); ++it ) {
        if ( (*it).m_uds == TDEIO::UDS_EXTRA && ++extra == 3 )
            return (*it).m_str;
    }
    return TQString::null;
}

static TQString selectedIdentityStatus( const KURL& url )
{
    TDEIO::UDSEntry entry;
    if ( !TDEIO::NetAccess::stat( url, entry, 0 ) )
        return TQString::null;
    unsigned int extra = 0;
    for ( TDEIO::UDSEntry::ConstIterator it = entry.begin(); it != entry.end(); ++it ) {
        if ( (*it).m_uds == TDEIO::UDS_EXTRA && ++extra == 4 )
            return (*it).m_str;
    }
    return TQString::null;
}

static bool replaceTextFile( const TQString& path, const TQString& before, const TQString& after )
{
    TQString contents = readFile( path );
    if ( contents.isNull() || !contents.contains( before ) )
        return false;
    contents.replace( before, after );
    return writeFile( path, contents.local8Bit() );
}

static KURL currentTrashURL( TrashImpl& impl, const TQString& origin )
{
    const TrashImpl::TrashedFileInfoList entries = impl.list();
    for ( TrashImpl::TrashedFileInfoList::const_iterator it = entries.begin(); it != entries.end(); ++it ) {
        const TrashImpl::TrashedFileInfo& entry = *it;
        if ( entry.origPath == origin )
            return TrashImpl::makeURL( entry.trashId, entry.fileId, TQString::null );
    }
    return KURL();
}

static bool trashFile( const TQString& path )
{
    KURL source;
    source.setPath( path );
    KURL destination;
    destination.setProtocol( "trash" );
    destination.setPath( "/" + source.fileName() );
    TDEIO::Job* job = TDEIO::moveAs( source, destination, false );
    const bool ok = TDEIO::NetAccess::synchronousRun( job, 0 );
    if ( !ok )
        fprintf( stderr, "trashFile(%s) failed (%d): %s\n", path.local8Bit().data(),
                 TDEIO::NetAccess::lastError(), TDEIO::NetAccess::lastErrorString().local8Bit().data() );
    return ok;
}

static TDEIO::Job* conditionalOperation( const KURL& url, int command, const TQString& expected )
{
    TQByteArray packed;
    TQDataStream stream( packed, IO_WriteOnly );
    stream << command << url;
    TDEIO::Job* job = TDEIO::special( url, packed, false );
    TDEIO::MetaData metaData;
    metaData["trash:expectedIdentity"] = expected;
    job->setMetaData( metaData );
    return job;
}

static bool expect( bool condition, const char* message )
{
    if ( condition ) {
        fprintf( stdout, "PASS: %s\n", message );
        return true;
    }
    fprintf( stderr, "FAIL: %s\n", message );
    return false;
}

static bool testInterprocessLock( TrashImpl& impl )
{
    int pipefd[2];
    if ( pipe( pipefd ) != 0 )
        return false;
    const int oldFlags = fcntl( pipefd[0], F_GETFL );
    fcntl( pipefd[0], F_SETFL, oldFlags | O_NONBLOCK );

    pid_t child;
    {
        TrashImpl::OperationLock parentLock( impl, 0 );
        if ( !parentLock.isLocked() ) {
            close( pipefd[0] ); close( pipefd[1] );
            return false;
        }
        child = fork();
        if ( child == 0 ) {
            close( pipefd[0] );
            TrashImpl::OperationLock childLock( impl, 0 );
            const char result = childLock.isLocked() ? 'L' : 'E';
            (void)write( pipefd[1], &result, 1 );
            close( pipefd[1] );
            _exit( childLock.isLocked() ? 0 : 1 );
        }
        if ( child < 0 ) {
            close( pipefd[0] ); close( pipefd[1] );
            return false;
        }
        usleep( 100000 );
        char result = 0;
        const ssize_t count = read( pipefd[0], &result, 1 );
        if ( count != -1 || ( errno != EAGAIN && errno != EWOULDBLOCK ) ) {
            close( pipefd[0] ); close( pipefd[1] );
            return false;
        }
    }

    close( pipefd[1] );
    fcntl( pipefd[0], F_SETFL, oldFlags );
    char result = 0;
    const ssize_t count = read( pipefd[0], &result, 1 );
    close( pipefd[0] );
    int status = 0;
    waitpid( child, &status, 0 );
    return count == 1 && result == 'L' && WIFEXITED( status ) && WEXITSTATUS( status ) == 0;
}

static bool testLockReleasedOnProcessExit( TrashImpl& impl )
{
    int pipefd[2];
    if ( pipe( pipefd ) != 0 )
        return false;
    const pid_t child = fork();
    if ( child == 0 ) {
        close( pipefd[0] );
        TrashImpl::OperationLock childLock( impl, 0 );
        const char result = childLock.isLocked() ? 'L' : 'E';
        (void)write( pipefd[1], &result, 1 );
        close( pipefd[1] );
        if ( childLock.isLocked() )
            raise( SIGKILL );
        _exit( 1 );
    }
    close( pipefd[1] );
    if ( child < 0 ) {
        close( pipefd[0] );
        return false;
    }
    char result = 0;
    const ssize_t count = read( pipefd[0], &result, 1 );
    close( pipefd[0] );
    int status = 0;
    waitpid( child, &status, 0 );
    if ( count != 1 || result != 'L' || !WIFSIGNALED( status ) || WTERMSIG( status ) != SIGKILL )
        return false;
    TrashImpl::OperationLock recoveredLock( impl, 0 );
    return recoveredLock.isLocked();
}

static bool testLockRejectsUnsafeInfoDirectory( TrashImpl& impl )
{
    const TrashImpl::TrashDirMap trashDirs = impl.trashDirectories();
    const TrashImpl::TrashDirMap::const_iterator homeTrash = trashDirs.find( 0 );
    if ( homeTrash == trashDirs.end() )
        return false;
    const TQString infoDir = homeTrash.data() + "/info";
    const TQString backupDir = homeTrash.data() + "/info-identity-test-backup";
    const TQCString encodedInfo = TQFile::encodeName( infoDir );
    const TQCString encodedBackup = TQFile::encodeName( backupDir );

    struct stat infoStat;
    if ( ::lstat( encodedInfo, &infoStat ) != 0 )
        return false;
    if ( ::chmod( encodedInfo, infoStat.st_mode | 0020 ) != 0 )
        return false;
    bool rejectedWritable = false;
    {
        TrashImpl::OperationLock lock( impl, 0 );
        rejectedWritable = !lock.isLocked();
    }
    (void)::chmod( encodedInfo, infoStat.st_mode & 07777 );
    if ( !rejectedWritable || ::access( encodedBackup, F_OK ) == 0 )
        return false;

    if ( ::rename( encodedInfo, encodedBackup ) != 0 )
        return false;
    if ( ::symlink( encodedBackup, encodedInfo ) != 0 ) {
        (void)::rename( encodedBackup, encodedInfo );
        return false;
    }
    bool rejectedSymlink = false;
    {
        TrashImpl::OperationLock lock( impl, 0 );
        rejectedSymlink = !lock.isLocked();
    }
    (void)::unlink( encodedInfo );
    const bool restored = ::rename( encodedBackup, encodedInfo ) == 0;
    return rejectedSymlink && restored;
}

static int runClientMode( int argc, char** argv )
{
    if ( argc < 3 ) return 2;
    const TQString mode = argv[2];
    if ( mode == "stat" && argc >= 4 ) {
        const KURL url( argv[3] );
        TDEIO::UDSEntry entry;
        const bool ok = TDEIO::NetAccess::stat( url, entry, 0 );
        bool hasIdentity = false;
        unsigned int extra = 0;
        if ( ok ) {
            for ( TDEIO::UDSEntry::ConstIterator it = entry.begin(); it != entry.end(); ++it ) {
                if ( (*it).m_uds == TDEIO::UDS_EXTRA && ++extra == 3 ) {
                    hasIdentity = !(*it).m_str.isEmpty();
                    break;
                }
            }
        }
        fprintf( stdout, "stat-ok=%d identity-present=%d\n", ok, hasIdentity );
        return ok ? 0 : 1;
    }
    if ( mode == "identity" && argc >= 4 ) {
        const TQString identity = selectedIdentity( KURL( argv[3] ) );
        fprintf( stdout, "identity=%s\n", identity.latin1() );
        return identity.isEmpty() ? 1 : 0;
    }
    if ( mode == "identity-status" && argc >= 4 ) {
        const TQString status = selectedIdentityStatus( KURL( argv[3] ) );
        fprintf( stdout, "identity-status=%s\n", status.latin1() );
        return status.isEmpty() ? 1 : 0;
    }
    if ( mode == "trash" && argc >= 4 ) {
        KURL source;
        source.setPath( TQString::fromLocal8Bit( argv[3] ) );
        KURL destination;
        destination.setProtocol( "trash" );
        destination.setPath( "/" + source.fileName() );
        TDEIO::Job* job = TDEIO::moveAs( source, destination, false );
        TQMap<TQString, TQString> resultMetaData;
        const bool ok = TDEIO::NetAccess::synchronousRun( job, 0, 0, 0, &resultMetaData );
        TQString actual = resultMetaData["trashURL-" + source.path()];
        if ( ok && actual.isEmpty() ) {
            TrashImpl impl;
            if ( impl.init() ) {
                const KURL url = currentTrashURL( impl, source.path() );
                actual = url.url();
            }
        }
        fprintf( stdout, "trash ok=%d error=%d message=%s url=%s\n", ok,
                 TDEIO::NetAccess::lastError(), TDEIO::NetAccess::lastErrorString().local8Bit().data(), actual.latin1() );
        return ok ? 0 : 1;
    }
    if ( ( mode == "restore" || mode == "conditional-restore" ) && argc >= 4 ) {
        KURL url( argv[3] );
        TQByteArray packed;
        TQDataStream stream( packed, IO_WriteOnly );
        stream << ( mode == "restore" ? 3 : 4 ) << url;
        TDEIO::Job* job = TDEIO::special( url, packed, false );
        if ( mode == "conditional-restore" ) {
            TDEIO::MetaData metadata;
            metadata["trash:expectedIdentity"] = argc >= 5 ? TQString::fromLocal8Bit( argv[4] ) : selectedIdentity( url );
            job->setMetaData( metadata );
        }
        const bool ok = TDEIO::NetAccess::synchronousRun( job, 0 );
        fprintf( stdout, "restore ok=%d error=%d %s\n", ok, TDEIO::NetAccess::lastError(), TDEIO::NetAccess::lastErrorString().latin1() );
        return ok ? 0 : 1;
    }
    if ( mode == "conditional-delete" && argc >= 4 ) {
        KURL url( argv[3] );
        const TQString identity = argc >= 5 ? TQString::fromLocal8Bit( argv[4] ) : selectedIdentity( url );
        TDEIO::Job* job = conditionalOperation( url, 5, identity );
        const bool ok = TDEIO::NetAccess::synchronousRun( job, 0 );
        fprintf( stdout, "conditional-delete ok=%d error=%d %s\n", ok, TDEIO::NetAccess::lastError(), TDEIO::NetAccess::lastErrorString().latin1() );
        return ok ? 0 : 1;
    }
    if ( mode == "delete" && argc >= 4 ) {
        const bool ok = TDEIO::NetAccess::del( KURL( argv[3] ), 0 );
        fprintf( stdout, "delete ok=%d error=%d %s\n", ok, TDEIO::NetAccess::lastError(), TDEIO::NetAccess::lastErrorString().latin1() );
        return ok ? 0 : 1;
    }
    if ( mode == "empty" ) {
        TQByteArray packed;
        TQDataStream stream( packed, IO_WriteOnly );
        stream << (int)1;
        TDEIO::Job* job = TDEIO::special( KURL( "trash:/" ), packed, false );
        const bool ok = TDEIO::NetAccess::synchronousRun( job, 0 );
        fprintf( stdout, "empty ok=%d error=%d %s\n", ok, TDEIO::NetAccess::lastError(), TDEIO::NetAccess::lastErrorString().latin1() );
        return ok ? 0 : 1;
    }
    if ( mode == "resize" ) {
        TrashImpl impl;
        if ( !impl.init() ) return 1;
        impl.resizeTrash( 0 );
        fprintf( stdout, "resize requested\n" );
        return 0;
    }
    if ( mode == "lock-probe" ) {
        TrashImpl impl;
        if ( !impl.init() ) return 1;
        const TrashImpl::TrashDirMap roots = impl.trashDirectories();
        const TQString infoPath = roots.find( 0 ) == roots.end() ? TQString::null : roots[0] + "/info";
        const int infoFd = ::open( TQFile::encodeName( infoPath ), O_RDONLY | O_DIRECTORY );
        struct stat infoStat;
        const int infoStatResult = infoFd >= 0 ? ::fstat( infoFd, &infoStat ) : -1;
        errno = 0;
        const int rawLock = infoFd >= 0 ? ::flock( infoFd, LOCK_EX ) : -2;
        const int rawError = errno;
        if ( rawLock == 0 ) (void)::flock( infoFd, LOCK_UN );
        if ( infoFd >= 0 ) ::close( infoFd );
        TrashImpl::OperationLock lock( impl, 0 );
        fprintf( stdout, "raw-lock=%d raw-errno=%d path=%s stat=%d uid=%ld euid=%ld mode=%o lock-available=%d legacy-allowed=%d\n",
                 rawLock, rawError, infoPath.local8Bit().data(), infoStatResult,
                 infoStatResult == 0 ? (long)infoStat.st_uid : -1L, (long)getuid(),
                 infoStatResult == 0 ? (unsigned int)infoStat.st_mode : 0U,
                 lock.isLocked(), lock.canProceedLegacy() );
        return lock.canProceedLegacy() ? 0 : 1;
    }
    if ( mode == "lock-hold" && argc >= 5 ) {
        TrashImpl impl;
        if ( !impl.init() ) return 1;
        TrashImpl::OperationLock lock( impl, 0 );
        if ( !lock.isLocked() ) {
            fprintf( stderr, "lock-hold could not acquire the real info-directory lock\n" );
            return 1;
        }
        if ( !writeFile( TQString::fromLocal8Bit( argv[3] ), "held\n" ) ) return 1;
        const TQString release( TQString::fromLocal8Bit( argv[4] ) );
        unsigned int elapsed = 0;
        while ( !TQFile::exists( release ) && elapsed < 60000 ) {
            ::usleep( 10000 );
            elapsed += 10;
        }
        if ( !TQFile::exists( release ) ) {
            fprintf( stderr, "lock-hold timed out while retaining the real lock\n" );
            return 1;
        }
        return 0;
    }
    return 2;
}

int main( int argc, char** argv )
{
    const bool clientMode = argc > 1 && TQString::fromLocal8Bit( argv[1] ) == "--client";
    const bool legacyVerificationUnavailableMode =
        argc > 1 && TQString::fromLocal8Bit( argv[1] ) == "--legacy-verification-unavailable";
#if !defined(TDE_TRASH_TEST_FORCE_IDENTITY_UNAVAILABLE)
    if ( legacyVerificationUnavailableMode ) {
        fprintf( stderr, "this focused mode requires TDE_TRASH_TEST_FORCE_IDENTITY_UNAVAILABLE\n" );
        return 2;
    }
#endif
    TQString xdg, sourceDir;
    if ( !clientMode && !createIdentityTestFixture( xdg, sourceDir ) ) {
        fprintf( stderr, "refusing to run identity tests without a newly created private fixture\n" );
        return 2;
    }
    if ( clientMode && !validateClientTrashFixture() ) {
        fprintf( stderr, "refusing client mode without a marked, owned Trash fixture in an isolated test namespace\n" );
        return 2;
    }
    if ( clientMode ) {
        setenv( "XDG_DATA_HOME", getenv( "TDE_TRASH_TEST_XDG" ), 1 );
        setenv( "TDE_FORK_SLAVES", "yes", 1 );
    }

    TDEApplication::disableAutoDcopRegistration();
    int tdeArgc = 1;
    char* tdeArgv[2] = { argv[0], 0 };
    TDECmdLineArgs::init( tdeArgc, tdeArgv, "testtrashidentity", 0, 0, 0, 0 );
    TDEApplication app;

    if ( clientMode )
        return runClientMode( argc, argv );

    TrashImpl impl;
    if ( !expect( impl.init(), "TrashImpl initialization" ) ||
         !expect( validateIdentityTrashFixture( xdg, impl ), "Trash root belongs to the exclusive test fixture" ) )
        return 1;

#if defined(TDE_TRASH_TEST_FORCE_IDENTITY_UNAVAILABLE)
    if ( legacyVerificationUnavailableMode ) {
        const TQString fileId = "legacy-verifier-unavailable";
        const TQString original = sourceDir + "/legacy-verifier-unavailable";
        const TQString payload = xdg + "/Trash/files/" + fileId;
        const TQString infoPath = xdg + "/Trash/info/" + fileId + ".trashinfo";
        const TQString metadata = TQString( "[Trash Info]\nPath=%1\nDeletionDate=2026-11-29T15:00:00\n" )
                                     .arg( original );
        if ( !expect( writeFile( payload, "legacy payload\n" ) &&
                      writeFile( infoPath, metadata.local8Bit() ) &&
                      ::chmod( TQFile::encodeName( infoPath ), 0600 ) == 0,
                      "create legacy metadata without a generation field" ) )
            return 1;
        TrashImpl::TrashedFileInfo info;
        const bool infoRead = impl.infoForFile( 0, fileId, info );
        if ( !expect( infoRead &&
                      info.identityStatus == TrashImpl::TrashedFileInfo::IdentityUnavailable &&
                      !info.hasStableIdentity && info.stableIdentity.isNull() &&
                      info.origPath == original && info.deletionDate.isValid(),
                      "legacy Path and DeletionDate remain readable while identity verification is unavailable" ) ) {
            fprintf( stderr, "fallback detail: read=%d status=%d stable=%d token-null=%d path=%s expected=%s date-valid=%d\n",
                     infoRead, (int)info.identityStatus, info.hasStableIdentity,
                     info.stableIdentity.isNull(), info.origPath.local8Bit().data(),
                     original.local8Bit().data(), info.deletionDate.isValid() );
            return 1;
        }
        bool found = false;
        const TrashImpl::TrashedFileInfoList entries = impl.list();
        for ( TrashImpl::TrashedFileInfoList::ConstIterator it = entries.begin(); it != entries.end(); ++it ) {
            if ( (*it).fileId == fileId &&
                 (*it).identityStatus == TrashImpl::TrashedFileInfo::IdentityUnavailable &&
                 (*it).origPath == original )
                found = true;
        }
        if ( !expect( found, "identity verification limits conditional use without hiding the legacy entry" ) )
            return 1;
        const KURL url( "trash:/0-legacy-verifier-unavailable" );
        if ( !expect( selectedIdentityStatus( url ) == "X-TDE-Identity-Status=unavailable",
                      "TDEIO does not downgrade unsupported verification to a legacy-absent state" ) )
            return 1;
        TDEIO::Job* conditionalRestore = conditionalOperation( url, 4, "test-expected-identity" );
        if ( !expect( !TDEIO::NetAccess::synchronousRun( conditionalRestore, 0 ),
                      "conditional Restore remains unavailable when identity verification is unsupported" ) )
            return 1;
        printf( "PASS legacy metadata remains available when identity verification is unavailable\n" );
        return 0;
    }
#endif

    if ( !expect( testInterprocessLock( impl ), "per-trash lock serializes independent processes" ) )
        return 1;
    if ( !expect( testLockReleasedOnProcessExit( impl ), "kernel releases the lock when its holder exits" ) )
        return 1;
    if ( !expect( testLockRejectsUnsafeInfoDirectory( impl ), "lock fails closed for writable or symlinked info directory" ) )
        return 1;

    const TQString original = sourceDir + "/same.txt";
    if ( !expect( writeFile( original, "object-A\n" ), "write A" ) ||
         !expect( trashFile( original ), "trash A using TDEIO" ) )
        return 1;
    const KURL urlA = currentTrashURL( impl, original );
    if ( !expect( !urlA.isEmpty(), "find A through TrashImpl listing" ) )
        return 1;
    const TQString selectedIdentityA = selectedIdentity( urlA );
    if ( !expect( !selectedIdentityA.isEmpty(), "read selected generation token from TDEIO UDS" ) )
        return 1;
    if ( !expect( TDEIO::NetAccess::del( urlA, 0 ), "delete A using TDEIO" ) )
        return 1;

    if ( !expect( writeFile( original, "object-B\n" ), "write B" ) ||
         !expect( trashFile( original ), "trash B using TDEIO" ) )
        return 1;
    const KURL urlB = currentTrashURL( impl, original );
    if ( !expect( !urlB.isEmpty(), "find B through TrashImpl listing" ) )
        return 1;
    fprintf( stderr, "selected-A=%s current-B=%s\n", urlA.url().latin1(), urlB.url().latin1() );
    // A conditional client has both the stale locator and the selected token.
    TDEIO::Job* staleConditional = conditionalOperation( urlA, 4, selectedIdentityA );
    const bool staleConditionalOK = TDEIO::NetAccess::synchronousRun( staleConditional, 0 );
    fprintf( stderr, "conditional-stale-result=%d error=%d %s\n", staleConditionalOK, TDEIO::NetAccess::lastError(), TDEIO::NetAccess::lastErrorString().latin1() );
    if ( !expect( !staleConditionalOK, "conditional Restore is rejected or reports stale identity" ) )
        return 1;

    if ( !expect( urlA == urlB, "conventional physical locator may be reused" ) )
        return 1;

    // Old clients have no generation precondition; document their legacy
    // limitation explicitly. The new conditional operation above is the guard.
    TQByteArray legacyArgs;
    TQDataStream legacyStream( legacyArgs, IO_WriteOnly );
    legacyStream << (int)3 << urlA;
    TDEIO::Job* staleLegacy = TDEIO::special( urlA, legacyArgs, false );
    const bool legacyRestored = TDEIO::NetAccess::synchronousRun( staleLegacy, 0 );
    fprintf( stderr, "stale-legacy-result=%d error=%d %s\n", legacyRestored, TDEIO::NetAccess::lastError(), TDEIO::NetAccess::lastErrorString().latin1() );
    if ( !expect( legacyRestored, "legacy Restore retains its unconditional semantics" ) )
        return 1;
    if ( !expect( readFile( original ) == "object-B\n", "legacy stale URL demonstrates old-client identity limit" ) )
        return 1;

    if ( !expect( writeFile( original, "object-C\n" ), "write C after legacy restore" ) ||
         !expect( trashFile( original ), "trash C after legacy restore" ) )
        return 1;
    const KURL urlCGeneration = currentTrashURL( impl, original );
    const TQString identityC = selectedIdentity( urlCGeneration );
    if ( !expect( !urlCGeneration.isEmpty() && !identityC.isEmpty(), "select C and its generation identity" ) )
        return 1;

    const TQString trashRoot = xdg + "/Trash/files/";
    TrashImpl::TrashedFileInfoList entries = impl.list();
    TQString idB;
    for ( TrashImpl::TrashedFileInfoList::const_iterator it = entries.begin(); it != entries.end(); ++it ) {
        const TrashImpl::TrashedFileInfo& entry = *it;
        if ( entry.origPath == original ) idB = entry.fileId;
    }
    if ( !expect( !idB.isEmpty() && readFile( trashRoot + idB ) == "object-C\n", "C remains stored after legacy behavior check" ) )
        return 1;

    if ( !expect( readFile( trashRoot + idB ) == "object-C\n", "conditional rejection preserves C" ) )
        return 1;

    TDEIO::Job* currentConditional = conditionalOperation( urlCGeneration, 4, identityC );
    if ( !expect( TDEIO::NetAccess::synchronousRun( currentConditional, 0 ), "conditional Restore accepts current identity" ) )
        return 1;
    if ( !expect( readFile( original ) == "object-C\n", "conditional Restore returns C to its origin" ) )
        return 1;

    const TQString deletePath = sourceDir + "/delete.txt";
    if ( !expect( writeFile( deletePath, "object-D\n" ), "write D" ) ||
         !expect( trashFile( deletePath ), "trash D" ) )
        return 1;
    const KURL urlC = currentTrashURL( impl, deletePath );
    TDEIO::Job* wrongDelete = conditionalOperation( urlC, 5, selectedIdentityA );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( wrongDelete, 0 ), "conditional Delete rejects mismatched identity" ) )
        return 1;
    if ( !expect( !currentTrashURL( impl, deletePath ).isEmpty(), "mismatched conditional Delete preserves C" ) )
        return 1;
    TDEIO::Job* currentDelete = conditionalOperation( urlC, 5, selectedIdentity( urlC ) );
    if ( !expect( TDEIO::NetAccess::synchronousRun( currentDelete, 0 ), "conditional Delete accepts current identity" ) )
        return 1;
    if ( !expect( currentTrashURL( impl, deletePath ).isEmpty(), "conditional Delete removes only C" ) )
        return 1;

    // The generation token is selected through UDS_EXTRA and is bound to the
    // conventional fileId. Missing, corrupt, changed, or duplicated fields
    // must not authorize a conditional operation.
    const TQString identityPath = sourceDir + "/identity-metadata.txt";
    if ( !expect( writeFile( identityPath, "metadata identity fixture\n" ) && trashFile( identityPath ),
                  "create metadata identity fixture" ) )
        return 1;
    const KURL identityURL = currentTrashURL( impl, identityPath );
    const TQString selectedToken = selectedIdentity( identityURL );
    const TQString physicalIdentityId = identityURL.path().section( '/', -1, -1 ).mid( 2 );
    const TQString identityInfoPath = xdg + "/Trash/info/" + physicalIdentityId + ".trashinfo";
    const TQString metadataBefore = readFile( identityInfoPath );
    const TQString markerLine = "X-TDE-Identity=" + selectedToken;
    if ( !expect( !selectedToken.isEmpty() && selectedToken != identityURL.path() && metadataBefore.contains( markerLine ),
                  "selected generation token differs from URL locator and is persisted" ) )
        return 1;
    if ( !expect( selectedIdentityStatus( identityURL ) == "X-TDE-Identity-Status=valid",
                  "TDEIO exposes valid generation status" ) )
        return 1;
    if ( !expect( replaceTextFile( identityInfoPath, markerLine, "" ), "remove identity extension fixture" ) )
        return 1;
    if ( !expect( selectedIdentityStatus( identityURL ) == "X-TDE-Identity-Status=absent",
                  "TDEIO distinguishes a genuinely absent identity" ) )
        return 1;
    TDEIO::Job* missingIdentityRestore = conditionalOperation( identityURL, 4, selectedToken );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( missingIdentityRestore, 0 ),
                  "conditional Restore rejects absent identity extension" ) )
        return 1;
    if ( !expect( writeFile( identityInfoPath, metadataBefore.local8Bit() ), "restore metadata after missing-field test" ) )
        return 1;
    if ( !expect( replaceTextFile( identityInfoPath, markerLine, "X-TDE-Identity=invalid" ),
                  "corrupt identity extension fixture" ) )
        return 1;
    if ( !expect( selectedIdentityStatus( identityURL ) == "X-TDE-Identity-Status=invalid",
                  "TDEIO explicitly reports a present invalid identity" ) )
        return 1;
    TDEIO::Job* corruptIdentityDelete = conditionalOperation( identityURL, 5, selectedToken );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( corruptIdentityDelete, 0 ),
                  "conditional Delete rejects malformed identity extension" ) )
        return 1;
    if ( !expect( writeFile( identityInfoPath, metadataBefore.local8Bit() ), "restore metadata after malformed-field test" ) )
        return 1;
    const TQString nonCanonicalToken = "tdeid-" + selectedToken.mid( 6 ).upper();
    if ( !expect( replaceTextFile( identityInfoPath, markerLine,
                                   "X-TDE-Identity=" + nonCanonicalToken ),
                  "make identity representation non-canonical" ) )
        return 1;
    TDEIO::Job* nonCanonicalIdentityRestore = conditionalOperation( identityURL, 4, selectedToken );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( nonCanonicalIdentityRestore, 0 ),
                  "conditional Restore rejects non-canonical identity encoding" ) )
        return 1;
    if ( !expect( writeFile( identityInfoPath, metadataBefore.local8Bit() ),
                  "restore metadata after non-canonical identity test" ) )
        return 1;
    const TQString changedToken = "tdeid-00000000000000000000000000000000" + selectedToken.mid( 38 );
    if ( !expect( replaceTextFile( identityInfoPath, markerLine, "X-TDE-Identity=" + changedToken ),
                  "alter identity extension fixture" ) )
        return 1;
    TDEIO::Job* alteredIdentityRestore = conditionalOperation( identityURL, 4, selectedToken );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( alteredIdentityRestore, 0 ),
                  "conditional Restore rejects identity altered after selection" ) )
        return 1;
    if ( !expect( writeFile( identityInfoPath, metadataBefore.local8Bit() ), "restore metadata after altered-field test" ) )
        return 1;
    const TQString duplicateInfoPath = xdg + "/Trash/info/identity-duplicate.trashinfo";
    if ( !expect( writeFile( duplicateInfoPath, metadataBefore.local8Bit() ), "create duplicate identity metadata fixture" ) )
        return 1;
    (void)::chmod( TQFile::encodeName( duplicateInfoPath ), 0600 );
    if ( !expect( impl.hasUniqueStableIdentity( 0, physicalIdentityId, selectedToken ) &&
                  !impl.hasUniqueStableIdentity( 0, "identity-duplicate", selectedToken ),
                  "identity is bound to the physical fileId; a copied marker cannot authorize another entry" ) )
        return 1;
    (void)::unlink( TQFile::encodeName( duplicateInfoPath ) );
    if ( !expect( writeFile( identityInfoPath, (metadataBefore + markerLine + "\n").local8Bit() ),
                  "duplicate identity field within one metadata record" ) )
        return 1;
    if ( !expect( selectedIdentityStatus( identityURL ) == "X-TDE-Identity-Status=invalid",
                  "TDEIO reports duplicate identity fields as invalid" ) )
        return 1;
    TDEIO::Job* duplicateFieldRestore = conditionalOperation( identityURL, 4, selectedToken );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( duplicateFieldRestore, 0 ),
                  "conditional Restore rejects duplicated identity key" ) )
        return 1;
    if ( !expect( writeFile( identityInfoPath, metadataBefore.local8Bit() ), "restore metadata after duplicate-field test" ) )
        return 1;
    const TQString unreadableIdentityBackup = xdg + "/identity-metadata-readable-backup";
    if ( !expect( ::rename( TQFile::encodeName( identityInfoPath ),
                            TQFile::encodeName( unreadableIdentityBackup ) ) == 0 &&
                  ::symlink( TQFile::encodeName( unreadableIdentityBackup ),
                             TQFile::encodeName( identityInfoPath ) ) == 0,
                  "make identity metadata unavailable through a symlink" ) )
        return 1;
    TrashImpl::TrashedFileInfo unavailableInfo;
    if ( !expect( !impl.infoForFile( 0, physicalIdentityId, unavailableInfo ) &&
                  unavailableInfo.identityStatus == TrashImpl::TrashedFileInfo::IdentityUnavailable,
                  "backend distinguishes metadata that cannot be safely read" ) )
        return 1;
    bool unavailableEntryListed = false;
    const TrashImpl::TrashedFileInfoList unavailableListing = impl.listForDisplay();
    for ( TrashImpl::TrashedFileInfoList::ConstIterator it = unavailableListing.begin();
          it != unavailableListing.end(); ++it ) {
        if ( (*it).fileId == physicalIdentityId &&
             (*it).identityStatus == TrashImpl::TrashedFileInfo::IdentityUnavailable )
            unavailableEntryListed = true;
    }
    if ( !expect( unavailableEntryListed,
                  "unavailable metadata remains visible as an explicitly unverified listing item" ) )
        return 1;
    (void)::unlink( TQFile::encodeName( identityInfoPath ) );
    if ( !expect( ::rename( TQFile::encodeName( unreadableIdentityBackup ),
                            TQFile::encodeName( identityInfoPath ) ) == 0,
                  "restore identity metadata after unavailable-state test" ) )
        return 1;

    const TQString fifoInfoBackup = xdg + "/identity-metadata-fifo-backup";
    if ( !expect( ::rename( TQFile::encodeName( identityInfoPath ),
                            TQFile::encodeName( fifoInfoBackup ) ) == 0 &&
                  ::mkfifo( TQFile::encodeName( identityInfoPath ), 0600 ) == 0,
                  "replace metadata with a FIFO fixture" ) )
        return 1;
    TrashImpl::TrashedFileInfo fifoInfo;
    if ( !expect( !impl.infoForFile( 0, physicalIdentityId, fifoInfo ) &&
                  fifoInfo.identityStatus == TrashImpl::TrashedFileInfo::IdentityUnavailable &&
                  fifoInfo.trashId == 0 && fifoInfo.fileId == physicalIdentityId &&
                  fifoInfo.physicalPath == trashRoot + physicalIdentityId &&
                  fifoInfo.origPath.isNull() && fifoInfo.deletionDate.isNull() &&
                  fifoInfo.stableIdentity.isNull() && !fifoInfo.hasStableIdentity,
                  "special metadata is rejected without inventing or leaving stale fields" ) )
        return 1;

    bool fifoListedForDisplay = false;
    const TrashImpl::TrashedFileInfoList fifoDisplayListing = impl.listForDisplay();
    for ( TrashImpl::TrashedFileInfoList::ConstIterator it = fifoDisplayListing.begin();
          it != fifoDisplayListing.end(); ++it ) {
        if ( (*it).fileId == physicalIdentityId &&
             (*it).identityStatus == TrashImpl::TrashedFileInfo::IdentityUnavailable )
            fifoListedForDisplay = true;
    }
    bool fifoListedForInternalPolicy = false;
    const TrashImpl::TrashedFileInfoList fifoInternalListing = impl.list();
    for ( TrashImpl::TrashedFileInfoList::ConstIterator it = fifoInternalListing.begin();
          it != fifoInternalListing.end(); ++it ) {
        if ( (*it).fileId == physicalIdentityId )
            fifoListedForInternalPolicy = true;
    }
    if ( !expect( fifoListedForDisplay && !fifoListedForInternalPolicy,
                  "unavailable records are visible only to the UI, not internal deletion policies" ) )
        return 1;
    (void)::unlink( TQFile::encodeName( identityInfoPath ) );
    if ( !expect( ::rename( TQFile::encodeName( fifoInfoBackup ),
                            TQFile::encodeName( identityInfoPath ) ) == 0,
                  "restore regular metadata after FIFO rejection test" ) )
        return 1;
    if ( !expect( readFile( trashRoot + physicalIdentityId ) == "metadata identity fixture\n" &&
                  TQFile::exists( identityInfoPath ), "identity validation failures preserve stored object" ) )
        return 1;

    const TQString unreadableInfo = xdg + "/Trash/info/unrelated-unreadable.trashinfo";
    if ( !expect( writeFile( unreadableInfo, "invalid unrelated record\n" ) &&
                  ::chmod( TQFile::encodeName( unreadableInfo ), 0000 ) == 0,
                  "prepare unreadable unrelated metadata record" ) )
        return 1;
    const TQString unrelatedSource = sourceDir + "/unrelated-record.txt";
    if ( !expect( writeFile( unrelatedSource, "unrelated-record-content\n" ) && trashFile( unrelatedSource ),
                  "create entry with unrelated unreadable metadata present" ) )
        return 1;
    const KURL unrelatedURL = currentTrashURL( impl, unrelatedSource );
    TDEIO::Job* unrelatedRestore = conditionalOperation( unrelatedURL, 4, selectedIdentity( unrelatedURL ) );
    const bool unrelatedRestoreOK = TDEIO::NetAccess::synchronousRun( unrelatedRestore, 0 );
    (void)::chmod( TQFile::encodeName( unreadableInfo ), 0600 );
    (void)TQFile::remove( unreadableInfo );
    if ( !expect( unrelatedRestoreOK && readFile( unrelatedSource ) == "unrelated-record-content\n",
                  "unreadable unrelated record does not globally block a valid conditional Restore" ) )
        return 1;

    // A stale conditional Delete must not consume a later object that has the
    // same original path. Exercise normal TDEIO operations for both
    // generations; the conventional locator may be reused, but the generation
    // token must not be.
    if ( !expect( writeFile( deletePath, "object-D-A\n" ), "write stale-delete A" ) ||
         !expect( trashFile( deletePath ), "trash stale-delete A" ) )
        return 1;
    const KURL staleDeleteURL = currentTrashURL( impl, deletePath );
    const TQString selectedStaleDeleteIdentity = selectedIdentity( staleDeleteURL );
    if ( !expect( !selectedStaleDeleteIdentity.isEmpty(), "capture A's generation token at selection" ) )
        return 1;
    if ( !expect( !staleDeleteURL.isEmpty() && TDEIO::NetAccess::del( staleDeleteURL, 0 ), "remove selected stale-delete A" ) )
        return 1;
    if ( !expect( writeFile( deletePath, "object-D-B\n" ) && trashFile( deletePath ), "trash replacement stale-delete B" ) )
        return 1;
    const KURL replacementDeleteURL = currentTrashURL( impl, deletePath );
    if ( !expect( !replacementDeleteURL.isEmpty() && replacementDeleteURL.url() == staleDeleteURL.url(),
                  "replacement B reuses the conventional physical locator" ) )
        return 1;
    TDEIO::Job* staleConditionalDelete = conditionalOperation( staleDeleteURL, 5, selectedStaleDeleteIdentity );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( staleConditionalDelete, 0 ),
                  "conditional Delete rejects stale A identity" ) )
        return 1;
    const TQString replacementDeleteId = replacementDeleteURL.path().section( '/', -1, -1 ).mid( 2 );
    if ( !expect( readFile( trashRoot + replacementDeleteId ) == "object-D-B\n",
                  "stale conditional Delete preserves replacement B" ) )
        return 1;
    TDEIO::Job* deleteReplacement = conditionalOperation( replacementDeleteURL, 5, selectedIdentity( replacementDeleteURL ) );
    if ( !expect( TDEIO::NetAccess::synchronousRun( deleteReplacement, 0 ), "conditional Delete removes selected B" ) )
        return 1;

    const TQString linkTarget = sourceDir + "/linktarget.txt";
    const TQString fileLink = sourceDir + "/linkfile";
    if ( !expect( writeFile( linkTarget, "link-target-preserved\n" ) &&
                  ::symlink( TQFile::encodeName( linkTarget ), TQFile::encodeName( fileLink ) ) == 0 &&
                  trashFile( fileLink ), "trash symlink to file" ) )
        return 1;
    const KURL fileLinkURL = currentTrashURL( impl, fileLink );
    TDEIO::Job* deleteFileLink = conditionalOperation( fileLinkURL, 5, selectedIdentity( fileLinkURL ) );
    if ( !expect( TDEIO::NetAccess::synchronousRun( deleteFileLink, 0 ) &&
                  readFile( linkTarget ) == "link-target-preserved\n", "Delete removes the link but preserves its file target" ) )
        return 1;

    const TQString dirTarget = sourceDir + "/linktargetdir";
    const TQString dirTargetFile = dirTarget + "/payload.txt";
    const TQString dirLink = sourceDir + "/linkdir";
    if ( !expect( TQDir().mkdir( dirTarget ) && writeFile( dirTargetFile, "directory-target-preserved\n" ) &&
                  ::symlink( TQFile::encodeName( dirTarget ), TQFile::encodeName( dirLink ) ) == 0 &&
                  trashFile( dirLink ), "trash symlink to directory" ) )
        return 1;
    const KURL dirLinkURL = currentTrashURL( impl, dirLink );
    TDEIO::Job* deleteDirLink = conditionalOperation( dirLinkURL, 5, selectedIdentity( dirLinkURL ) );
    if ( !expect( TDEIO::NetAccess::synchronousRun( deleteDirLink, 0 ) &&
                  readFile( dirTargetFile ) == "directory-target-preserved\n", "Delete removes directory link without chmod or deletion of target" ) )
        return 1;

    const TQString brokenLink = sourceDir + "/brokenlink";
    if ( !expect( ::symlink( "missing-target", TQFile::encodeName( brokenLink ) ) == 0 &&
                  trashFile( brokenLink ), "trash broken symlink" ) )
        return 1;
    const KURL brokenURL = currentTrashURL( impl, brokenLink );
    TDEIO::Job* restoreBroken = conditionalOperation( brokenURL, 4, selectedIdentity( brokenURL ) );
    char linkBuffer[256];
    if ( !expect( TDEIO::NetAccess::synchronousRun( restoreBroken, 0 ), "Restore broken symlink as a link object" ) )
        return 1;
    const ssize_t linkLength = ::readlink( TQFile::encodeName( brokenLink ), linkBuffer, sizeof( linkBuffer ) - 1 );
    if ( !expect( linkLength > 0, "restored broken link exists" ) ) return 1;
    linkBuffer[linkLength] = '\0';
    if ( !expect( TQString::fromLocal8Bit( linkBuffer ) == "missing-target", "broken symlink target text preserved" ) )
        return 1;

    const TQString restrictedDir = sourceDir + "/write-search-only";
    const TQString restrictedFile = restrictedDir + "/restore.txt";
    if ( !expect( TQDir().mkdir( restrictedDir ) && writeFile( restrictedFile, "write-search-only\n" ) &&
                  trashFile( restrictedFile ), "prepare write/search-only destination test" ) )
        return 1;
    const KURL restrictedURL = currentTrashURL( impl, restrictedFile );
    if ( !expect( ::chmod( TQFile::encodeName( restrictedDir ), 0311 ) == 0,
                  "make original destination searchable/writable but unreadable" ) )
        return 1;
    TDEIO::Job* restrictedRestore = conditionalOperation( restrictedURL, 4, selectedIdentity( restrictedURL ) );
    const bool restrictedRestoreOK = TDEIO::NetAccess::synchronousRun( restrictedRestore, 0 );
    (void)::chmod( TQFile::encodeName( restrictedDir ), 0700 );
    if ( !expect( restrictedRestoreOK && readFile( restrictedFile ) == "write-search-only\n",
                  "conditional Restore succeeds without read permission on destination directory" ) )
        return 1;

    const TQString legacyRestrictedDir = sourceDir + "/legacy-write-search-only";
    const TQString legacyRestrictedFile = legacyRestrictedDir + "/restore.txt";
    if ( !expect( TQDir().mkdir( legacyRestrictedDir ) &&
                  writeFile( legacyRestrictedFile, "legacy-write-search-only\n" ) &&
                  trashFile( legacyRestrictedFile ), "prepare legacy write/search-only restore" ) )
        return 1;
    const KURL legacyRestrictedURL = currentTrashURL( impl, legacyRestrictedFile );
    if ( !expect( ::chmod( TQFile::encodeName( legacyRestrictedDir ), 0311 ) == 0,
                  "restrict legacy destination directory permissions" ) )
        return 1;
    TQByteArray legacyRestoreData;
    TQDataStream legacyRestoreStream( legacyRestoreData, IO_WriteOnly );
    legacyRestoreStream << (int)3 << legacyRestrictedURL;
    TDEIO::Job* legacyRestrictedRestore = TDEIO::special( legacyRestrictedURL, legacyRestoreData, false );
    const bool legacyRestrictedRestoreOK = TDEIO::NetAccess::synchronousRun( legacyRestrictedRestore, 0 );
    (void)::chmod( TQFile::encodeName( legacyRestrictedDir ), 0700 );
    if ( !expect( legacyRestrictedRestoreOK && readFile( legacyRestrictedFile ) == "legacy-write-search-only\n",
                  "legacy Restore retains rename permission semantics without directory read access" ) )
        return 1;

    const TQString folderLink = sourceDir + "/storedfolder";
    const TQString childLink = folderLink + "/childlink";
    const TQString deleteChildLink = folderLink + "/deletechild";
    const TQString nestedDir = folderLink + "/nested";
    const TQString nestedFile = nestedDir + "/payload.txt";
    const TQString escapedVictim = sourceDir + "/outside-victim.txt";
    const TQString escapeLink = folderLink + "/escape";
    if ( !expect( TQDir().mkdir( folderLink ) && TQDir().mkdir( nestedDir ) &&
                  writeFile( nestedFile, "nested-payload\n" ) &&
                  writeFile( escapedVictim, "outside-object-must-survive\n" ) &&
                  ::symlink( TQFile::encodeName( sourceDir ), TQFile::encodeName( escapeLink ) ) == 0 &&
                  ::symlink( TQFile::encodeName( linkTarget ), TQFile::encodeName( childLink ) ) == 0 &&
                  ::symlink( TQFile::encodeName( linkTarget ), TQFile::encodeName( deleteChildLink ) ) == 0 &&
                  trashFile( folderLink ), "trash directory containing a symlink" ) )
        return 1;
    const KURL folderURL = currentTrashURL( impl, folderLink );
    const TQString folderId = folderURL.path().section( '/', -1, -1 ).mid( 2 );
    const TQString folderPayload = xdg + "/Trash/files/" + folderId;
    const TQString folderInfo = xdg + "/Trash/info/" + folderId + ".trashinfo";
    if ( !expect( TQDir().mkdir( folderLink ) && TQDir().mkdir( folderLink + "/escape" ),
                  "recreate original folder and ordinary destination directory for descendant Restore" ) )
        return 1;
    const KURL traversalURL = TrashImpl::makeURL( 0, folderId, "../linktarget.txt" );
    TDEIO::Job* traversalDelete = conditionalOperation( traversalURL, 5, selectedIdentity( folderURL ) );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( traversalDelete, 0 ) &&
                  readFile( linkTarget ) == "link-target-preserved\n" &&
                  TQFile::exists( folderPayload ) && TQFile::exists( folderInfo ),
                  "conditional descendant Delete rejects path traversal" ) )
        return 1;
    const KURL symlinkTraversalURL = TrashImpl::makeURL( 0, folderId, "escape/outside-victim.txt" );
    TDEIO::Job* symlinkTraversalRestore = conditionalOperation( symlinkTraversalURL, 4, selectedIdentity( folderURL ) );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( symlinkTraversalRestore, 0 ) &&
                  readFile( escapedVictim ) == "outside-object-must-survive\n" &&
                  TQFile::exists( folderPayload ) && TQFile::exists( folderInfo ),
                  "conditional descendant Restore rejects an intermediate symlink escaping stored root" ) )
        return 1;
    const KURL encodedTraversalURL( "trash:/0-" + folderId + "/%2e%2e/outside-victim.txt" );
    TDEIO::Job* encodedTraversalRestore = conditionalOperation( encodedTraversalURL, 4, selectedIdentity( folderURL ) );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( encodedTraversalRestore, 0 ) &&
                  readFile( escapedVictim ) == "outside-object-must-survive\n" &&
                  TQFile::exists( folderPayload ) && TQFile::exists( folderInfo ),
                  "URL-encoded dot-dot cannot escape the selected Trash root after KURL normalization" ) )
        return 1;
    const char* invalidRelativePaths[] = { "/absolute", "a//b", "a/./b", "a/../b" };
    for ( unsigned int i = 0; i < sizeof( invalidRelativePaths ) / sizeof( invalidRelativePaths[0] ); ++i ) {
        const KURL invalidURL = TrashImpl::makeURL( 0, folderId, invalidRelativePaths[i] );
        TDEIO::Job* invalidRestore = conditionalOperation( invalidURL, 4, selectedIdentity( folderURL ) );
        if ( !expect( !TDEIO::NetAccess::synchronousRun( invalidRestore, 0 ) &&
                      TQFile::exists( folderPayload ) && TQFile::exists( folderInfo ),
                      "conditional descendant Restore rejects empty/absolute/noncanonical path components" ) )
            return 1;
    }
    const KURL symlinkAncestorURL = TrashImpl::makeURL( 0, folderId, "deletechild/payload" );
    TDEIO::Job* symlinkAncestorDelete = conditionalOperation( symlinkAncestorURL, 5, selectedIdentity( folderURL ) );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( symlinkAncestorDelete, 0 ) &&
                  readFile( linkTarget ) == "link-target-preserved\n" && TQFile::exists( folderInfo ),
                  "conditional descendant Delete will not traverse a symlink ancestor" ) )
        return 1;
    const KURL deleteStoredLinkURL = TrashImpl::makeURL( 0, folderId, "deletechild" );
    TDEIO::Job* deleteStoredLink = conditionalOperation( deleteStoredLinkURL, 5, selectedIdentity( folderURL ) );
#ifdef TDE_TEST_TRASH_DESCENDANT_DELETE
    if ( !expect( TDEIO::NetAccess::synchronousRun( deleteStoredLink, 0 ) &&
                  TQFile::exists( folderPayload ) && TQFile::exists( folderInfo ) &&
                  readFile( linkTarget ) == "link-target-preserved\n",
                  "conditional Delete of stored symlink preserves root and target" ) )
        return 1;
#else
    if ( !expect( !TDEIO::NetAccess::synchronousRun( deleteStoredLink, 0 ) &&
                  TQFile::exists( folderPayload + "/deletechild" ) &&
                  TQFile::exists( folderPayload ) && TQFile::exists( folderInfo ),
                  "core rejects conditional Delete of a descendant" ) )
        return 1;
#endif
    const KURL deleteStoredDirectoryURL = TrashImpl::makeURL( 0, folderId, "nested" );
    TDEIO::Job* deleteStoredDirectory = conditionalOperation( deleteStoredDirectoryURL, 5, selectedIdentity( folderURL ) );
#ifdef TDE_TEST_TRASH_DESCENDANT_DELETE
    if ( !expect( TDEIO::NetAccess::synchronousRun( deleteStoredDirectory, 0 ) &&
                  TQFile::exists( folderPayload ) && TQFile::exists( folderInfo ) &&
                  !TQFile::exists( folderPayload + "/nested" ),
                  "conditional Delete of descendant directory preserves stored root" ) )
        return 1;
#else
    if ( !expect( !TDEIO::NetAccess::synchronousRun( deleteStoredDirectory, 0 ) &&
                  TQFile::exists( folderPayload + "/nested/payload.txt" ) &&
                  TQFile::exists( folderPayload ) && TQFile::exists( folderInfo ),
                  "core rejects conditional Delete of a descendant directory" ) )
        return 1;
#endif
    const KURL storedChildURL = TrashImpl::makeURL( 0, folderId, "childlink" );
    TDEIO::Job* restoreStoredChild = conditionalOperation( storedChildURL, 4, selectedIdentity( folderURL ) );
    if ( !expect( TDEIO::NetAccess::synchronousRun( restoreStoredChild, 0 ) &&
                  TQFile::exists( folderPayload ) && TQFile::exists( folderInfo ) &&
                  readFile( linkTarget ) == "link-target-preserved\n",
                  "descendant Restore preserves the stored root, metadata and symlink target" ) )
        return 1;
    const ssize_t storedLinkLength = ::readlink( TQFile::encodeName( childLink ), linkBuffer, sizeof( linkBuffer ) - 1 );
    if ( !expect( storedLinkLength > 0, "restored descendant remains a symlink" ) ) return 1;
    linkBuffer[storedLinkLength] = '\0';
    if ( !expect( TQString::fromLocal8Bit( linkBuffer ) == linkTarget,
                  "symlink inside stored directory remains a symlink after descendant Restore" ) )
        return 1;

    // Legacy entries have no generation marker. Even if their old physical
    // basename looks like a generated token, conditional operations must fail
    // closed rather than assert an identity that was never recorded.
    const TQString legacyId = "tde-00000000000000000000000000000000";
    const TQString legacyPayload = trashRoot + legacyId;
    const TQString legacyInfo = xdg + "/Trash/info/" + legacyId + ".trashinfo";
    const TQString legacyOrigin = sourceDir + "/legacy.txt";
    if ( !expect( writeFile( legacyPayload, "legacy-object\n" ), "write legacy payload" ) )
        return 1;
    TQFile legacyInfoFile( legacyInfo );
    if ( !expect( legacyInfoFile.open( IO_WriteOnly ), "create legacy metadata" ) )
        return 1;
    TQTextStream legacyInfoStream( &legacyInfoFile );
    legacyInfoStream << "[Trash Info]\nPath=" << legacyOrigin << "\nDeletionDate=2026-11-28T12:00:00\n";
    legacyInfoFile.close();
    (void)::chmod( TQFile::encodeName( legacyInfo ), 0600 );
    const KURL legacyURL = TrashImpl::makeURL( 0, legacyId, TQString::null );
    TDEIO::Job* legacyConditionalRestore = conditionalOperation( legacyURL, 4, legacyURL.path() );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( legacyConditionalRestore, 0 ),
                  "conditional Restore rejects legacy entry without stable identity" ) )
        return 1;
    TDEIO::Job* legacyConditionalDelete = conditionalOperation( legacyURL, 5, legacyURL.path() );
    if ( !expect( !TDEIO::NetAccess::synchronousRun( legacyConditionalDelete, 0 ),
                  "conditional Delete rejects legacy entry without stable identity" ) )
        return 1;
    if ( !expect( readFile( legacyPayload ) == "legacy-object\n" && TQFile::exists( legacyInfo ),
                  "conditional rejection preserves legacy payload and metadata" ) )
        return 1;

    const char* crossFilesystemTargetArgument = getenv( "TDE_TRASH_TEST_CROSSFS_TARGET" );
    if ( crossFilesystemTargetArgument ) {
        const TQString badTargetFile = sourceDir + "/crossfs-target-is-file";
        const TQString badTargetContents = "do not replace this pre-existing file\n";
        const TQString badTargetLink = sourceDir + "/crossfs-target-is-symlink";
        const TQString badTargetDirectory = sourceDir + "/crossfs-target-real-directory";
        const TQString occupiedParent = sourceDir + "/crossfs-target-occupied-parent";
        const TQString occupiedChild = "tde-trash-identity-run-" + TQString::number( (long)getpid() );
        TQString rejectedFixture;
        if ( !expect( writeFile( badTargetFile, badTargetContents.latin1() ) &&
                      !createExclusiveCrossFilesystemFixture( badTargetFile, "must-not-be-created", rejectedFixture ) &&
                      readFile( badTargetFile ) == badTargetContents,
                      "reject a file as a cross-filesystem parent and preserve its contents" ) ||
             !expect( createOwnedDirectory( badTargetDirectory ) &&
                      writeFile( badTargetDirectory + "/sentinel", "symlink target stays intact\n" ) &&
                      ::symlink( TQFile::encodeName( badTargetDirectory ), TQFile::encodeName( badTargetLink ) ) == 0 &&
                      !createExclusiveCrossFilesystemFixture( badTargetLink, "must-not-be-created", rejectedFixture ) &&
                      readFile( badTargetDirectory + "/sentinel" ) == "symlink target stays intact\n",
                      "reject a symlinked cross-filesystem parent without touching its target" ) ||
             !expect( createOwnedDirectory( occupiedParent ) &&
                      createOwnedDirectory( occupiedParent + "/" + occupiedChild ) &&
                      writeFile( occupiedParent + "/" + occupiedChild + "/sentinel", "preserve occupied directory\n" ) &&
                      !createExclusiveCrossFilesystemFixture( occupiedParent, occupiedChild, rejectedFixture ) &&
                      readFile( occupiedParent + "/" + occupiedChild + "/sentinel" ) == "preserve occupied directory\n",
                      "reject a pre-existing fixture directory and preserve its contents" ) )
            return 1;

        const TQString crossFilesystemParent = TQString::fromLocal8Bit( crossFilesystemTargetArgument );
        TQString crossFilesystemTarget;
        const TQString crossFilesystemFixtureName = "tde-trash-identity-run-" + TQString::number( (long)getpid() );
        if ( !expect( createExclusiveCrossFilesystemFixture( crossFilesystemParent, crossFilesystemFixtureName,
                                                             crossFilesystemTarget ),
                      "create an exclusive cross-filesystem subdirectory" ) )
            return 1;
        struct stat trashFilesystemStat;
        struct stat targetFilesystemStat;
        if ( !expect( ::stat( TQFile::encodeName( xdg + "/Trash/files" ), &trashFilesystemStat ) == 0 &&
                      ::stat( TQFile::encodeName( crossFilesystemTarget ), &targetFilesystemStat ) == 0 &&
                      trashFilesystemStat.st_dev != targetFilesystemStat.st_dev,
                      "cross-filesystem test uses distinct source and destination devices" ) )
            return 1;
        fprintf( stdout, "crossfs-source-device=%lu target-device=%lu\n",
                 (unsigned long)trashFilesystemStat.st_dev, (unsigned long)targetFilesystemStat.st_dev );
        const TQString crossPath = crossFilesystemTarget + "/crossfilesystem.bin";
        const TQString crossSource = sourceDir + "/crossfilesystem_source.bin";
        if ( !expect( writeFile( crossSource, "cross-filesystem-object\n" ) && trashFile( crossSource ),
                      "create cross-filesystem source with TDEIO" ) )
            return 1;
        const KURL crossURL = currentTrashURL( impl, crossSource );
        const TQString crossFileId = crossURL.path().section( '/', -1, -1 ).mid( 2 );
        const TQString crossIdentity = selectedIdentity( crossURL );
        const TQString crossInfo = xdg + "/Trash/info/" + crossFileId + ".trashinfo";
        const TQString crossInfoText = TQString( "[Trash Info]\nPath=%1\nDeletionDate=2026-11-28T13:00:00\nX-TDE-Identity=%2\n" )
                                          .arg( crossPath ).arg( crossIdentity );
        if ( !expect( !crossURL.isEmpty() && !crossIdentity.isEmpty() && writeFile( crossInfo, crossInfoText.latin1() ),
                      "prepare isolated cross-filesystem metadata fixture" ) )
            return 1;
        TDEIO::Job* crossRestore = conditionalOperation( crossURL, 4, crossIdentity );
        if ( !expect( TDEIO::NetAccess::synchronousRun( crossRestore, 0 ), "staged cross-filesystem Restore" ) ||
             !expect( readFile( crossPath ) == "cross-filesystem-object\n", "cross-filesystem payload hash/content" ) ||
             !expect( !TQFile::exists( xdg + "/Trash/files/" + crossFileId ) && !TQFile::exists( crossInfo ),
                      "successful staged Restore consumes only its source and metadata" ) )
            return 1;

        const TQString fullPath = crossFilesystemTarget + "/crossfilesystem-full.bin";
        const TQString fullSource = sourceDir + "/crossfilesystem-full-source.bin";
        if ( !expect( writeLargeFile( fullSource, 24 * 1024 * 1024 ) && trashFile( fullSource ),
                      "create payload larger than the isolated destination filesystem" ) )
            return 1;
        const KURL fullURL = currentTrashURL( impl, fullSource );
        const TQString fullId = fullURL.path().section( '/', -1, -1 ).mid( 2 );
        const TQString fullIdentity = selectedIdentity( fullURL );
        const TQString fullInfo = xdg + "/Trash/info/" + fullId + ".trashinfo";
        const TQString fullInfoText = TQString( "[Trash Info]\nPath=%1\nDeletionDate=2026-11-28T13:00:00\nX-TDE-Identity=%2\n" )
                                         .arg( fullPath ).arg( fullIdentity );
        if ( !expect( !fullIdentity.isEmpty() && writeFile( fullInfo, fullInfoText.latin1() ),
                      "set isolated full-filesystem destination metadata" ) )
            return 1;
        TDEIO::Job* fullRestore = conditionalOperation( fullURL, 4, fullIdentity );
        if ( !expect( !TDEIO::NetAccess::synchronousRun( fullRestore, 0 ),
                      "cross-filesystem Restore reports ENOSPC for oversized payload" ) ||
             !expect( TQFile::exists( xdg + "/Trash/files/" + fullId ) && TQFile::exists( fullInfo ) &&
                      !TQFile::exists( fullPath ),
                      "ENOSPC preserves stored source and metadata without publishing a partial file" ) )
            return 1;

        const TQString noWriteDir = crossFilesystemTarget + "/no-write";
        const TQString permissionSource = sourceDir + "/crossfilesystem-permission-source.bin";
        if ( !expect( ::mkdir( TQFile::encodeName( noWriteDir ), 0700 ) == 0 &&
                      writeFile( permissionSource, "permission-payload\n" ) && trashFile( permissionSource ),
                      "prepare cross-filesystem destination permission fixture" ) )
            return 1;
        const KURL permissionURL = currentTrashURL( impl, permissionSource );
        const TQString permissionId = permissionURL.path().section( '/', -1, -1 ).mid( 2 );
        const TQString permissionIdentity = selectedIdentity( permissionURL );
        const TQString permissionInfo = xdg + "/Trash/info/" + permissionId + ".trashinfo";
        const TQString permissionPath = noWriteDir + "/permission.bin";
        const TQString permissionInfoText = TQString( "[Trash Info]\nPath=%1\nDeletionDate=2026-11-28T13:00:00\nX-TDE-Identity=%2\n" )
                                              .arg( permissionPath ).arg( permissionIdentity );
        if ( !expect( !permissionIdentity.isEmpty() && writeFile( permissionInfo, permissionInfoText.latin1() ) &&
                      ::chmod( TQFile::encodeName( noWriteDir ), 0500 ) == 0,
                      "make cross-filesystem destination parent non-writable" ) )
            return 1;
        TDEIO::Job* permissionRestore = conditionalOperation( permissionURL, 4, permissionIdentity );
        const bool permissionResult = TDEIO::NetAccess::synchronousRun( permissionRestore, 0 );
        (void)::chmod( TQFile::encodeName( noWriteDir ), 0700 );
        if ( !expect( !permissionResult && TQFile::exists( xdg + "/Trash/files/" + permissionId ) &&
                      TQFile::exists( permissionInfo ) && !TQFile::exists( permissionPath ),
                      "cross-filesystem permission failure preserves the Trash source" ) )
            return 1;
        printf( "PASS EXDEV ENOSPC and permission failures preserve payloads and metadata\n" );

        const TQString conflictPath = crossFilesystemTarget + "/crossfilesystem-conflict.bin";
        const TQString conflictSource = sourceDir + "/crossfilesystem_conflict_source.bin";
        if ( !expect( writeFile( conflictPath, "keep-existing-target\n" ) &&
                      writeFile( conflictSource, "trash-payload\n" ) && trashFile( conflictSource ),
                      "prepare cross-filesystem conflict" ) )
            return 1;
        printf( "PASS isolated cross-filesystem Restore staging and no-overwrite conflict\n" );
        const KURL conflictURL = currentTrashURL( impl, conflictSource );
        const TQString conflictId = conflictURL.path().section( '/', -1, -1 ).mid( 2 );
        const TQString conflictIdentity = selectedIdentity( conflictURL );
        const TQString conflictInfo = xdg + "/Trash/info/" + conflictId + ".trashinfo";
        const TQString conflictText = TQString( "[Trash Info]\nPath=%1\nDeletionDate=2026-11-28T13:00:00\nX-TDE-Identity=%2\n" )
                                         .arg( conflictPath ).arg( conflictIdentity );
        if ( !expect( !conflictURL.isEmpty() && !conflictIdentity.isEmpty() && writeFile( conflictInfo, conflictText.latin1() ),
                      "prepare conflict metadata" ) )
            return 1;
        TDEIO::Job* conflictRestore = conditionalOperation( conflictURL, 4, conflictIdentity );
        if ( !expect( !TDEIO::NetAccess::synchronousRun( conflictRestore, 0 ),
                      "cross-filesystem Restore rejects occupied destination" ) ||
             !expect( readFile( conflictPath ) == "keep-existing-target\n" &&
                      readFile( xdg + "/Trash/files/" + conflictId ) == "trash-payload\n" &&
                      TQFile::exists( conflictInfo ), "cross-filesystem conflict preserves both objects" ) )
            return 1;
    }

    printf( "PASS: generation identity, stale conditional Restore/Delete, legacy compatibility, symlinks, descendants, and TDEIO\n" );
    return 0;
}
