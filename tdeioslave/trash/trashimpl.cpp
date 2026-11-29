/* This file is part of the TDE project
   Copyright (C) 2004 David Faure <faure@kde.org>

   This library is free software; you can redistribute it and/or
   modify it under the terms of the GNU Library General Public
   License as published by the Free Software Foundation; either
   version 2 of the License, or (at your option) any later version.

   This library is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Library General Public License for more details.

   You should have received a copy of the GNU Library General Public License
   along with this library; see the file COPYING.LIB.  If not, write to
   the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
   Boston, MA 02110-1301, USA.
*/

#include "trashimpl.h"
#include "discspaceutil.h"
#include "trash_constant.h"

#include <tdelocale.h>
#include <klargefile.h>
#include <tdeio/renamedlg.h>
#include <tdeio/job.h>
#include <kdebug.h>
#include <kurl.h>
#include <kdirnotify_stub.h>
#include <tdeglobal.h>
#include <tdestandarddirs.h>
#include <tdeglobalsettings.h>
#include <kmountpoint.h>
#include <tdemessagebox.h>
#include <tdefileitem.h>
#include <tdeio/chmodjob.h>
#include <tdeio/slavebase.h>

#include <tqapplication.h>
#include <tqeventloop.h>
#include <tqfile.h>
#include <tqdir.h>

#include <sys/stat.h>
#include <sys/types.h>
#include <sys/param.h>
#include <sys/file.h>
#include <sys/syscall.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <signal.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <vector>
#include <algorithm>
#if defined(__linux__)
#include <linux/fs.h>
extern "C" int renameat2( int, const char*, int, const char*, unsigned int ) __attribute__((weak));
#endif

namespace {

class ScopedSignalMask
{
public:
    ScopedSignalMask( int signalNumber ) : m_active( false )
    {
        sigset_t signalSet;
        sigemptyset( &signalSet );
        sigaddset( &signalSet, signalNumber );
        m_active = ::sigprocmask( SIG_BLOCK, &signalSet, &m_previous ) == 0;
    }

    ~ScopedSignalMask()
    {
        if ( m_active )
            (void)::sigprocmask( SIG_SETMASK, &m_previous, 0 );
    }

    bool isActive() const { return m_active; }

private:
    sigset_t m_previous;
    bool m_active;
};

static bool createRandomToken( const TQString& prefix, TQString& token )
{
    static const char hex[] = "0123456789abcdef";
    unsigned char randomBytes[16];
    int fd = ::open( "/dev/urandom", O_RDONLY );
    if ( fd < 0 )
        return false;

    size_t offset = 0;
    while ( offset < sizeof( randomBytes ) ) {
        const ssize_t count = ::read( fd, randomBytes + offset, sizeof( randomBytes ) - offset );
        if ( count < 0 && errno == EINTR )
            continue;
        if ( count <= 0 ) {
            ::close( fd );
            return false;
        }
        offset += count;
    }
    ::close( fd );

    TQString suffix;
    for ( unsigned int i = 0; i < sizeof( randomBytes ); ++i ) {
        suffix += hex[randomBytes[i] >> 4];
        suffix += hex[randomBytes[i] & 0x0f];
    }
    token = prefix + suffix;
    return true;
}

static bool createTrashFileId( TQString& fileId )
{
    // Staging names are private temporary locators, not persisted Trash names.
    return createRandomToken( "tde-", fileId );
}

static bool quarantineCanceledStage( int parentFd, const TQCString& stageName,
                                    TQCString& quarantineName )
{
#if defined(__linux__) && defined(RENAME_NOREPLACE)
    // A nested CopyJob result can precede termination of its file-slave
    // worker. Move the private stage out of the path it was writing instead
    // of recursively deleting files that may still have open writers.
    for ( int attempt = 0; attempt < 16; ++attempt ) {
        TQString token;
        if ( !createTrashFileId( token ) )
            return false;
        const TQCString quarantine = TQFile::encodeName( "." + token + ".restore-canceled" );
        if ( !::renameat2 ) {
            errno = ENOTSUP;
            return false;
        }
        if ( ::renameat2( parentFd, stageName, parentFd, quarantine, RENAME_NOREPLACE ) == 0 ) {
            quarantineName = quarantine;
            return true;
        }
        if ( errno != EEXIST )
            return false;
    }
    return false;
#else
    (void)parentFd;
    (void)stageName;
    errno = ENOTSUP;
    return false;
#endif
}

static bool validStableIdentity( const TQString& identity )
{
    if ( identity.length() < 41 || !identity.startsWith( "tdeid-" ) || identity[38] != '-' )
        return false;
    for ( unsigned int i = 6; i < 38; ++i ) {
        const TQChar c = identity[i];
        if ( !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) )
            return false;
    }
    if ( (identity.length() - 39) % 2 != 0 )
        return false;
    for ( unsigned int i = 39; i < identity.length(); ++i ) {
        const TQChar c = identity[i];
        if ( !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) )
            return false;
    }
    return true;
}

static TQString stableIdentityForFileId( const TQString& identity, const TQString& fileId )
{
    static const char hex[] = "0123456789abcdef";
    const TQCString encoded = TQFile::encodeName( fileId );
    TQString result = identity + '-';
    for ( unsigned int i = 0; i < encoded.length(); ++i ) {
        const unsigned char byte = static_cast<unsigned char>( encoded[i] );
        result += hex[byte >> 4];
        result += hex[byte & 0x0f];
    }
    return result;
}

static bool stableIdentityMatchesFileId( const TQString& identity, const TQString& fileId )
{
    if ( !validStableIdentity( identity ) )
        return false;
    const TQString randomPart = identity.left( 38 );
    return stableIdentityForFileId( randomPart, fileId ) == identity;
}

enum StableIdentityReadResult { StableIdentityReadAvailable, StableIdentityReadUnavailable };

static bool safeInfoFileForLegacyRead( const TQCString& encodedPath )
{
    struct stat before;
    if ( ::lstat( encodedPath, &before ) != 0 || !S_ISREG( before.st_mode ) ||
         before.st_uid != getuid() || (before.st_mode & 0022) )
        return false;

    // O_NONBLOCK is ignored for regular files, and prevents a replacement by
    // a FIFO from hanging the compatibility check on systems without
    // O_NOFOLLOW (or filesystems which reject that flag).
    const int fd = ::open( encodedPath, O_RDONLY | O_NONBLOCK );
    if ( fd < 0 )
        return false;
    struct stat opened;
    struct stat after;
    const bool safe = ::fstat( fd, &opened ) == 0 && ::lstat( encodedPath, &after ) == 0 &&
                      S_ISREG( opened.st_mode ) && opened.st_uid == getuid() &&
                      !(opened.st_mode & 0022) && opened.st_dev == before.st_dev &&
                      opened.st_ino == before.st_ino && S_ISREG( after.st_mode ) &&
                      after.st_dev == opened.st_dev && after.st_ino == opened.st_ino;
    ::close( fd );
    return safe;
}

static bool noFollowUnsupported( int errorNumber )
{
    if ( errorNumber == EINVAL )
        return true;
#if defined(ENOTSUP)
    if ( errorNumber == ENOTSUP )
        return true;
#endif
#if defined(EOPNOTSUPP) && (!defined(ENOTSUP) || EOPNOTSUPP != ENOTSUP)
    if ( errorNumber == EOPNOTSUPP )
        return true;
#endif
    return false;
}

static StableIdentityReadResult readStableIdentityField( const TQString& path,
                                                          TQString& identity,
                                                          unsigned int& occurrences,
                                                          bool& safeForLegacyRead )
{
    identity = TQString::null;
    occurrences = 0;
    safeForLegacyRead = false;
    const TQCString encodedPath = TQFile::encodeName( path );
    int fd = -1;
    struct stat pathStat;
    bool pathStatAvailable = false;
#if defined(O_NOFOLLOW) && !defined(TDE_TRASH_TEST_FORCE_IDENTITY_UNAVAILABLE)
    if ( ::lstat( encodedPath, &pathStat ) != 0 || !S_ISREG( pathStat.st_mode ) ||
         pathStat.st_uid != getuid() || (pathStat.st_mode & 0022) )
        return StableIdentityReadUnavailable;
    pathStatAvailable = true;
    fd = ::open( encodedPath, O_RDONLY | O_NOFOLLOW | O_NONBLOCK );
    if ( fd < 0 ) {
        const int openError = errno;
        if ( noFollowUnsupported( openError ) )
            safeForLegacyRead = safeInfoFileForLegacyRead( encodedPath );
        return StableIdentityReadUnavailable;
    }
#else
    safeForLegacyRead = safeInfoFileForLegacyRead( encodedPath );
    return StableIdentityReadUnavailable;
#endif
    struct stat st;
    if ( ::fstat( fd, &st ) != 0 || !S_ISREG( st.st_mode ) || st.st_uid != getuid() ||
         (st.st_mode & 0022) ||
         (pathStatAvailable && (pathStat.st_dev != st.st_dev || pathStat.st_ino != st.st_ino)) ) {
        ::close( fd );
        return StableIdentityReadUnavailable;
    }
    safeForLegacyRead = true;
    FILE* file = ::fdopen( fd, "r" );
    if ( !file ) {
        ::close( fd );
        return StableIdentityReadUnavailable;
    }
    // A filesystem component may be up to NAME_MAX bytes; the identity stores
    // its hex encoding after the random generation token.
    char line[1024];
    while ( ::fgets( line, sizeof( line ), file ) ) {
        static const char key[] = "X-TDE-Identity=";
        if ( strncmp( line, key, sizeof( key ) - 1 ) != 0 )
            continue;
        ++occurrences;
        char* value = line + sizeof( key ) - 1;
        value[strcspn( value, "\r\n" )] = '\0';
        identity = TQString::fromLatin1( value );
    }
    const bool readOK = !::ferror( file );
    ::fclose( file );
    return readOK ? StableIdentityReadAvailable : StableIdentityReadUnavailable;
}

static int renameNoReplace( int oldDirFd, const char* oldName, int newDirFd, const char* newName )
{
#if defined(__linux__) && defined(RENAME_NOREPLACE)
    if ( ::renameat2 )
        return ::renameat2( oldDirFd, oldName, newDirFd, newName, RENAME_NOREPLACE );
    errno = ENOTSUP;
    return -1;
#else
    errno = ENOTSUP;
    return -1;
#endif
}

static int openRenameDirectoryFlags()
{
#if defined(O_PATH)
    return O_PATH | O_DIRECTORY;
#else
    return O_RDONLY | O_DIRECTORY;
#endif
}

static bool removeTreeAt( int parentFd, const char* name )
{
    struct stat entryStat;
    if ( ::fstatat( parentFd, name, &entryStat, AT_SYMLINK_NOFOLLOW ) != 0 )
        return errno == ENOENT;

    if ( !S_ISDIR( entryStat.st_mode ) )
        return ::unlinkat( parentFd, name, 0 ) == 0;

    const int childFd = ::openat( parentFd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW );
    if ( childFd < 0 )
        return false;
    if ( ::fchmod( childFd, entryStat.st_mode | S_IRWXU ) != 0 ) {
        ::close( childFd );
        return false;
    }
    const int scanFd = ::dup( childFd );
    DIR* directory = scanFd >= 0 ? ::fdopendir( scanFd ) : 0;
    if ( !directory ) {
        if ( scanFd >= 0 ) ::close( scanFd );
        ::close( childFd );
        return false;
    }

    bool ok = true;
    struct dirent* item;
    while ( (item = ::readdir( directory )) != 0 ) {
        if ( strcmp( item->d_name, "." ) == 0 || strcmp( item->d_name, ".." ) == 0 )
            continue;
        if ( !removeTreeAt( childFd, item->d_name ) ) {
            ok = false;
            break;
        }
    }
    ::closedir( directory );
    ::close( childFd );
    if ( !ok )
        return false;
    return ::unlinkat( parentFd, name, AT_REMOVEDIR ) == 0;
}

struct TrashLockTarget {
    int trashId;
    TQString path;
    int fd;
    dev_t device;
    ino_t inode;
    bool lockUnavailable;
};

static bool directoryLockUnsupported( int errorNumber )
{
    // ENOSYS and the explicit operation/filesystem-not-supported errors are
    // evidence that this locking primitive is unavailable. EINVAL, EBADF and
    // ENOLCK can instead indicate a programming or transient resource error;
    // callers must fail rather than silently drop interprocess protection.
    return errorNumber == ENOSYS || errorNumber == ENOTSUP || errorNumber == EOPNOTSUPP;
}

static bool trashLockTargetLess( const TrashLockTarget& left, const TrashLockTarget& right )
{
    if ( left.device != right.device ) return left.device < right.device;
    if ( left.inode != right.inode ) return left.inode < right.inode;
    return left.path < right.path;
}

static TQString parentPath( const TQString& path )
{
    const int slash = path.findRev( '/' );
    if ( slash < 0 ) return TQString( "." );
    if ( slash == 0 ) return TQString( "/" );
    return path.left( slash );
}

static TQString baseName( const TQString& path )
{
    return path.section( '/', -1, -1, TQString::SectionSkipEmpty );
}

static bool safeRelativePath( const TQString& path )
{
    if ( path.isEmpty() || path[0] == '/' || path[path.length() - 1] == '/' )
        return false;
    int start = 0;
    while ( start < (int)path.length() ) {
        const int slash = path.find( '/', start );
        const int end = slash < 0 ? path.length() : slash;
        const TQString component = path.mid( start, end - start );
        if ( component.isEmpty() || component == "." || component == ".." || component.contains( '\0' ) )
            return false;
        start = end + 1;
    }
    return true;
}

}

TrashImpl::OperationLock::OperationLock( TrashImpl& impl, int trashId, const OperationLock* inheritedLock )
    : m_fd( -1 ), m_trashId( trashId ), m_lockUnavailable( false )
{
    if ( inheritedLock ) {
        if ( inheritedLock->protectsTrash( trashId ) )
            m_fd = -2;
        else if ( inheritedLock->canProceedLegacy() )
            m_lockUnavailable = true;
        return;
    }
    if ( !impl.init() )
        return;
    const TQString infoDirectory = impl.trashDirectoryPath( trashId ) + "/info";
#if defined(O_DIRECTORY) && defined(O_NOFOLLOW)
    const TQCString encodedDirectory = TQFile::encodeName( infoDirectory );
    m_fd = ::open( encodedDirectory, O_RDONLY | O_DIRECTORY | O_NOFOLLOW );
#else
    // Conditional jobs still fail closed; legacy jobs may preserve their
    // historical behavior without cross-process locking on this platform.
    m_lockUnavailable = true;
    return;
#endif
    if ( m_fd < 0 ) {
        m_lockUnavailable = directoryLockUnsupported( errno );
        return;
    }

    struct stat openedDirectory;
    struct stat namedDirectory;
    const TQCString encodedDirectoryAgain = TQFile::encodeName( infoDirectory );
    if ( ::fstat( m_fd, &openedDirectory ) != 0 ||
         ::lstat( encodedDirectoryAgain, &namedDirectory ) != 0 ||
         !S_ISDIR( openedDirectory.st_mode ) || !S_ISDIR( namedDirectory.st_mode ) ||
         openedDirectory.st_uid != getuid() || namedDirectory.st_uid != getuid() ||
         (openedDirectory.st_mode & 0022) || (namedDirectory.st_mode & 0022) ||
         openedDirectory.st_dev != namedDirectory.st_dev || openedDirectory.st_ino != namedDirectory.st_ino ) {
        ::close( m_fd );
        m_fd = -1;
        return;
    }

    int lockResult;
    do {
        lockResult = ::flock( m_fd, LOCK_EX );
    } while ( lockResult != 0 && errno == EINTR );
    if ( lockResult != 0 || ::lstat( encodedDirectoryAgain, &namedDirectory ) != 0 ||
         namedDirectory.st_dev != openedDirectory.st_dev || namedDirectory.st_ino != openedDirectory.st_ino ) {
        const int lockError = errno;
        m_lockUnavailable = lockResult != 0 && directoryLockUnsupported( lockError );
        if ( lockResult == 0 )
            (void)::flock( m_fd, LOCK_UN );
        ::close( m_fd );
        m_fd = -1;
    }
}

TrashImpl::OperationLock::~OperationLock()
{
    if ( m_fd >= 0 ) {
        ::flock( m_fd, LOCK_UN );
        ::close( m_fd );
    }
}

TrashImpl::TrashImpl() :
    TQObject(),
    m_lastErrorCode( 0 ),
    m_initStatus( InitToBeDone ),
    m_lastId( 0 ),
    m_homeDevice( 0 ),
    m_trashDirectoriesScanned( false ),
    m_mibEnum( TDEGlobal::locale()->fileEncodingMib() ),
    // not using tdeio_trashrc since TDEIO uses that one already for tdeio_trash
    // so better have a separate one, for faster parsing by e.g. kmimetype.cpp
    m_config( "trashrc" ),
    m_activeCopyJob( 0 ),
    m_copyCancellationSource( 0 )
{
    connect( &m_copyCancellationTimer, TQ_SIGNAL(timeout()),
             this, TQ_SLOT(checkCopyCancellation()) );
    KDE_struct_stat buff;
    if ( KDE_lstat( TQFile::encodeName( TQDir::homeDirPath() ), &buff ) == 0 ) {
        m_homeDevice = buff.st_dev;
    } else {
        kdError() << "Should never happen: couldn't stat $HOME " << strerror( errno ) << endl;
    }
}

/**
 * Test if a directory exists, create otherwise
 * @param _name full path of the directory
 * @return errorcode, or 0 if the dir was created or existed already
 * Warning, don't use return value like a bool
 */
int TrashImpl::testDir( const TQString &_name ) const
{
  DIR *dp = opendir( TQFile::encodeName(_name) );
  if ( !dp )
  {
    TQString name = _name;
    if ( name.endsWith( "/" ) )
      name.truncate( name.length() - 1 );
    TQCString path = TQFile::encodeName(name);

    bool ok = ::mkdir( path, S_IRWXU ) == 0;
    if ( !ok && errno == EEXIST ) {
#if 0 // this would require to use SlaveBase's method to ask the question
        //int ret = KMessageBox::warningYesNo( 0, i18n("%1 is a file, but TDE needs it to be a directory. Move it to %2.orig and create directory?").arg(name).arg(name) );
        //if ( ret == KMessageBox::Yes ) {
#endif
            if ( ::rename( path, path + ".orig" ) == 0 ) {
                ok = ::mkdir( path, S_IRWXU ) == 0;
            } else { // foo.orig existed already. How likely is that?
                ok = false;
            }
            if ( !ok ) {
                return TDEIO::ERR_DIR_ALREADY_EXIST;
            }
#if 0
        //} else {
        //    return 0;
        //}
#endif
    }
    if ( !ok )
    {
        //KMessageBox::sorry( 0, i18n( "Couldn't create directory %1. Check for permissions." ).arg( name ) );
        kdWarning() << "could not create " << name << endl;
        return TDEIO::ERR_COULD_NOT_MKDIR;
    } else {
        kdDebug() << name << " created." << endl;
    }
  }
  else // exists already
  {
    closedir( dp );
  }
  return 0; // success
}

bool TrashImpl::init()
{
    if ( m_initStatus == InitOK )
        return true;
    if ( m_initStatus == InitError )
        return false;

    // Check the trash directory and its info and files subdirs
    // see also kdesktop/init.cpp for first time initialization
    m_initStatus = InitError;
    // $XDG_DATA_HOME/Trash, i.e. ~/.local/share/Trash by default.
    const TQString xdgDataDir = TDEGlobal::dirs()->localxdgdatadir();
    if ( !TDEStandardDirs::makeDir( xdgDataDir, 0700 ) ) {
        kdWarning() << "failed to create " << xdgDataDir << endl;
        return false;
    }

    const TQString trashDir = xdgDataDir + "Trash";
    int err;
    if ( ( err = testDir( trashDir ) ) ) {
        error( err, trashDir );
        return false;
    }
    if ( ( err = testDir( trashDir + "/info" ) ) ) {
        error( err, trashDir + "/info" );
        return false;
    }
    if ( ( err = testDir( trashDir + "/files" ) ) ) {
        error( err, trashDir + "/files" );
        return false;
    }
    m_trashDirectories.insert( 0, trashDir );
    m_initStatus = InitOK;
    kdDebug() << k_funcinfo << "initialization OK, home trash dir: " << trashDir << endl;
    return true;
}

int TrashImpl::trashDirectoryIdForPath( const TQString& origPath )
{
    return findTrashDirectory( origPath );
}

void TrashImpl::migrateOldTrash()
{
    kdDebug() << k_funcinfo << endl;
    const TQString oldTrashDir = TDEGlobalSettings::trashPath();
    const TQStrList entries = listDir( oldTrashDir );
    bool allOK = true;
    TQStrListIterator entryIt( entries );
    for (; entryIt.current(); ++entryIt) {
        TQString srcPath = TQFile::decodeName( *entryIt );
        if ( srcPath == "." || srcPath == ".." || srcPath == ".directory" )
            continue;
        srcPath.prepend( oldTrashDir ); // make absolute
        int trashId;
        TQString fileId;
        trashId = trashDirectoryIdForPath( srcPath );
        if ( trashId < 0 ) {
            allOK = false;
            continue;
        }
        OperationLock lock( *this, trashId );
        if ( !lock.canProceedLegacy() ) {
            allOK = false;
            continue;
        }
        if ( !createInfo( srcPath, trashId, fileId ) ) {
            kdWarning() << "Trash migration: failed to create info for " << srcPath << endl;
            allOK = false;
        } else {
            bool ok = moveToTrash( srcPath, trashId, fileId );
            if ( !ok ) {
                (void)deleteInfo( trashId, fileId );
                kdWarning() << "Trash migration: failed to create info for " << srcPath << endl;
                allOK = false;
            } else {
                kdDebug() << "Trash migration: moved " << srcPath << endl;
            }
        }
    }
    if ( allOK ) {
        // We need to remove the old one, otherwise the desktop will have two trashcans...
        kdDebug() << "Trash migration: all OK, removing old trash directory" << endl;
        synchronousDel( oldTrashDir, false, true );
    }
}

bool TrashImpl::createInfo( const TQString& origPath, int& trashId, TQString& fileId )
{
    kdDebug() << k_funcinfo << origPath << endl;
    // Check source
    const TQCString origPath_c( TQFile::encodeName( origPath ) );
    KDE_struct_stat buff_src;
    if ( KDE_lstat( origPath_c.data(), &buff_src ) == -1 ) {
        if ( errno == EACCES )
           error( TDEIO::ERR_ACCESS_DENIED, origPath );
        else
           error( TDEIO::ERR_DOES_NOT_EXIST, origPath );
        return false;
    }

    // Choose destination trash
    trashId = findTrashDirectory( origPath );
    if ( trashId < 0 ) {
        kdWarning() << "OUCH - internal error, TrashImpl::findTrashDirectory returned " << trashId << endl;
        return false; // ### error() needed?
    }
    kdDebug() << k_funcinfo << "trashing to " << trashId << endl;

    // Keep the conventional physical name for FreeDesktop interoperability.
    // X-TDE-Identity is the independent generation token checked by conditional
    // jobs; a reused locator therefore cannot authorize an operation on a new
    // object. The per-trash lock serializes name selection among TDE clients.
    KURL originalURL;
    originalURL.setPath( origPath );
    const TQString originalName = originalURL.fileName();
    KURL infoURL;
    infoURL.setPath( infoPath( trashId, originalName ) );
    KURL baseDirectory;
    baseDirectory.setPath( infoURL.directory() );
    int fd = -1;
    TQString infoFilePath;
    TQString stableIdentity;
    unsigned int attempts = 0;
    do {
        ++attempts;
        infoFilePath = infoURL.path();
        kdDebug() << k_funcinfo << "trying to create " << infoFilePath << endl;
        fd = ::open( TQFile::encodeName( infoFilePath ), O_WRONLY | O_CREAT | O_EXCL, 0600 );
        if ( fd < 0 && errno == EEXIST ) {
            infoURL.setFileName( TDEIO::RenameDlg::suggestName( baseDirectory, infoURL.fileName() ) );
        } else if ( fd < 0 ) {
            error( TDEIO::ERR_COULD_NOT_WRITE, infoFilePath );
            return false;
        }
        if ( fd >= 0 ) {
            fileId = infoURL.fileName();
            fileId.truncate( fileId.length() - 10 );
            KDE_struct_stat existingPayload;
            if ( KDE_lstat( TQFile::encodeName( filesPath( trashId, fileId ) ), &existingPayload ) == 0 ) {
                ::close( fd );
                TQFile::remove( infoFilePath );
                fd = -1;
                infoURL.setFileName( TDEIO::RenameDlg::suggestName( baseDirectory, infoURL.fileName() ) );
            } else if ( errno != ENOENT ) {
                ::close( fd );
                TQFile::remove( infoFilePath );
                error( TDEIO::ERR_ACCESS_DENIED, filesPath( trashId, fileId ) );
                return false;
            }
        }
    } while ( fd < 0 && attempts < 16 );
    if ( fd < 0 ) {
        error( TDEIO::ERR_COULD_NOT_WRITE, infoPath( trashId, "" ) );
        return false;
    }

    TQString generationToken;
    if ( !createRandomToken( "tdeid-", generationToken ) ) {
        ::close( fd );
        TQFile::remove( infoFilePath );
        error( TDEIO::ERR_COULD_NOT_WRITE, infoFilePath );
        return false;
    }
    // The conventional fileId is an active-generation discriminator, not the
    // identity itself. Binding it into the random token gives active entries
    // deterministic uniqueness without scanning every .trashinfo on every
    // insertion. The random component prevents a reused fileId from reusing
    // its former generation identity.
    stableIdentity = stableIdentityForFileId( generationToken, fileId );

    FILE* file = ::fdopen( fd, "w" );
    if ( !file ) {
        ::close( fd );
        TQFile::remove( infoFilePath );
        error( TDEIO::ERR_COULD_NOT_WRITE, infoFilePath );
        return false;
    }

    // Contents of the info file. We could use TDESimpleConfig, but that would
    // mean closing and reopening fd, i.e. opening a race condition...
    TQCString info = "[Trash Info]\n";
    info += "Path=";
    // Escape filenames according to the way they are encoded on the filesystem
    // All this to basically get back to the raw 8-bit representation of the filename...
    if ( trashId == 0 ) // home trash: absolute path
        info += KURL::encode_string( origPath, m_mibEnum ).latin1();
    else
        info += KURL::encode_string( makeRelativePath( topDirectoryPath( trashId ), origPath ), m_mibEnum ).latin1();
    info += "\n";
    info += "DeletionDate=";
    info += TQDateTime::currentDateTime().toString( TQt::ISODate ).latin1();
    info += "\n";
    info += "X-TDE-Identity=";
    info += stableIdentity.latin1();
    info += "\n";
    size_t sz = info.size() - 1; // avoid trailing 0 from QCString

    size_t written = ::fwrite(info.data(), 1, sz, file);
    if ( written != sz ) {
        ::fclose( file );
        TQFile::remove( infoFilePath );
        error( TDEIO::ERR_DISK_FULL, infoFilePath );
        return false;
    }

    bool closeError = false;
    if ( ::fflush( file ) != 0 )
        closeError = true;
    if ( ::fsync( fileno( file ) ) != 0 )
        closeError = true;
    if ( ::fclose( file ) != 0 )
        closeError = true;
    if ( closeError ) {
        TQFile::remove( infoFilePath );
        error( TDEIO::ERR_COULD_NOT_WRITE, infoFilePath );
        return false;
    }

    kdDebug() << k_funcinfo << "info file created in trashId=" << trashId << " : " << fileId << endl;
    return true;
}

TQString TrashImpl::makeRelativePath( const TQString& topdir, const TQString& path )
{
    const TQString realPath = TDEStandardDirs::realFilePath( path );
    // topdir ends with '/'
    if ( realPath.startsWith( topdir ) ) {
        const TQString rel = realPath.mid( topdir.length() );
        Q_ASSERT( rel[0] != '/' );
        return rel;
    } else { // shouldn't happen...
        kdWarning() << "Couldn't make relative path for " << realPath << " (" << path << "), with topdir=" << topdir << endl;
        return realPath;
    }
}

TQString TrashImpl::infoPath( int trashId, const TQString& fileId ) const
{
    TQString trashPath = trashDirectoryPath( trashId );
    trashPath += "/info/";
    trashPath += fileId;
    trashPath += ".trashinfo";
    return trashPath;
}

TQString TrashImpl::filesPath( int trashId, const TQString& fileId ) const
{
    TQString trashPath = trashDirectoryPath( trashId );
    trashPath += "/files/";
    trashPath += fileId;
    return trashPath;
}

bool TrashImpl::deleteInfo( int trashId, const TQString& fileId )
{
    bool ok = TQFile::remove( infoPath( trashId, fileId ) );
    if ( ok )
        fileRemoved();
    return ok;
}

bool TrashImpl::moveToTrash( const TQString& origPath, int trashId, const TQString& fileId )
{
    kdDebug() << k_funcinfo << endl;
    if ( !adaptTrashSize( origPath, trashId ) )
        return false;

    const TQString dest = filesPath( trashId, fileId );
    if ( !move( origPath, dest ) ) {
        // Maybe the move failed due to no permissions to delete source.
        // In that case, delete dest to keep things consistent, since TDEIO doesn't do it.
        if ( TQFileInfo( dest ).isFile() )
            TQFile::remove( dest );
        else
            synchronousDel( dest, false, true );
        return false;
    }
    fileAdded();
    return true;
}

bool TrashImpl::moveFromTrash( const TQString& dest, int trashId, const TQString& fileId,
                              const TQString& relativePath, bool overwrite, bool noReplace,
                              const TDEIO::SlaveBase* cancellationSource )
{
    // Conditional restores of descendants must stay rooted at the selected
    // stored directory. Do not let path concatenation follow an intermediate
    // symlink out of that directory. The final component is intentionally not
    // opened: renameat() moves a final symlink itself, as required.
    if ( noReplace && !overwrite && !relativePath.isEmpty() ) {
#if !defined(O_DIRECTORY) || !defined(O_NOFOLLOW) || !defined(AT_SYMLINK_NOFOLLOW)
        error( TDEIO::ERR_UNSUPPORTED_ACTION, relativePath );
        return false;
#else
        if ( !safeRelativePath( relativePath ) ) {
            error( TDEIO::ERR_ACCESS_DENIED, relativePath );
            return false;
        }

        const TQCString rootPath = TQFile::encodeName( filesPath( trashId, fileId ) );
        int sourceFd = ::open( rootPath, openRenameDirectoryFlags() | O_NOFOLLOW );
        if ( sourceFd < 0 ) {
            error( errno == EACCES ? TDEIO::ERR_ACCESS_DENIED : TDEIO::ERR_DOES_NOT_EXIST,
                   filesPath( trashId, fileId ) );
            return false;
        }
        std::vector<int> openedDirectories;
        openedDirectories.push_back( sourceFd );

        int componentStart = 0;
        int systemError = 0;
        TQCString leafName;
        while ( true ) {
            const int slash = relativePath.find( '/', componentStart );
            const int end = slash < 0 ? relativePath.length() : slash;
            const TQString component = relativePath.mid( componentStart, end - componentStart );
            const TQCString componentName = TQFile::encodeName( component );
            if ( slash < 0 ) {
                struct stat leafStat;
                if ( ::fstatat( sourceFd, componentName, &leafStat, AT_SYMLINK_NOFOLLOW ) != 0 )
                    systemError = errno;
                else
                    leafName = componentName;
                break;
            }

            const int childFd = ::openat( sourceFd, componentName,
                                          openRenameDirectoryFlags() | O_NOFOLLOW );
            if ( childFd < 0 ) {
                systemError = errno;
                break;
            }
            sourceFd = childFd;
            openedDirectories.push_back( childFd );
            componentStart = end + 1;
        }

        const TQCString destParentName = TQFile::encodeName( parentPath( dest ) );
        const TQCString destLeafName = TQFile::encodeName( baseName( dest ) );
        int destFd = -1;
        if ( !systemError ) {
            destFd = ::open( destParentName, openRenameDirectoryFlags() );
            if ( destFd < 0 )
                systemError = errno;
        }
        if ( !systemError && renameNoReplace( sourceFd, leafName, destFd, destLeafName ) != 0 )
            systemError = errno;

        if ( destFd >= 0 )
            ::close( destFd );
        for ( std::vector<int>::reverse_iterator it = openedDirectories.rbegin();
              it != openedDirectories.rend(); ++it )
            ::close( *it );

        if ( systemError == 0 )
            return true;
        if ( systemError == EXDEV ) {
            // The generic CopyJob accepts a pathname and would resolve the
            // descendant again, outside the pinned directory descriptors.
            // Fail closed until staging can copy from these descriptors.
            error( TDEIO::ERR_UNSUPPORTED_ACTION,
                   TQString::fromLatin1( "safe cross-filesystem descendant restore is unavailable" ) );
        } else if ( systemError == EACCES || systemError == EPERM ) {
            error( TDEIO::ERR_ACCESS_DENIED, dest );
        } else if ( systemError == ENOENT ) {
            error( TDEIO::ERR_DOES_NOT_EXIST, relativePath );
        } else if ( systemError == EEXIST ) {
            error( TDEIO::ERR_FILE_ALREADY_EXIST, dest );
        } else {
            error( TDEIO::ERR_CANNOT_RENAME, relativePath );
        }
        return false;
#endif
    }

    TQString src = filesPath( trashId, fileId );
    if ( !relativePath.isEmpty() ) {
        src += '/';
        src += relativePath;
    }
    if ( !move( src, dest, noReplace && !overwrite, cancellationSource ) )
        return false;
    return true;
}

bool TrashImpl::move( const TQString& src, const TQString& dest, bool noReplace,
                      const TDEIO::SlaveBase* cancellationSource )
{
    int systemError = 0;
    if ( directRename( src, dest, noReplace, systemError ) ) {
        // This notification is done by TDEIO::moveAs when using the code below
        // But if we do a direct rename we need to do the notification ourselves
        KDirNotify_stub allDirNotify( "*", "KDirNotify*" );
        KURL urlDest; urlDest.setPath( dest );
        urlDest.setPath( urlDest.directory() );
        allDirNotify.FilesAdded( urlDest );
        return true;
    }
    if ( systemError == EXDEV ) {
        if ( noReplace )
            return copyOrMoveViaStage( src, dest, true, cancellationSource );
        // Preserve the established legacy move/copy behavior across
        // filesystems. The conditional path above has stricter publication
        // guarantees and never falls back to this unconditional job.
    } else {
        return false;
    }

    KURL urlSrc, urlDest;
    urlSrc.setPath( src );
    urlDest.setPath( dest );
    kdDebug() << k_funcinfo << urlSrc << " -> " << urlDest << endl;
    TDEIO::CopyJob* job = TDEIO::moveAs( urlSrc, urlDest, false );
#ifdef TDEIO_COPYJOB_HAS_SETINTERACTIVE
    job->setInteractive( false );
#endif
    connect( job, TQ_SIGNAL( result(TDEIO::Job *) ),
             this, TQ_SLOT( jobFinished(TDEIO::Job *) ) );
    tqApp->eventLoop()->enterLoop();

    return m_lastErrorCode == 0;
}

void TrashImpl::jobFinished(TDEIO::Job* job)
{
    kdDebug() << k_funcinfo << " error=" << job->error() << endl;
    if ( m_activeCopyJob == job ) {
        m_activeCopyJob = 0;
        m_copyCancellationTimer.stop();
    }
    error( job->error(), job->errorText() );
    tqApp->eventLoop()->exitLoop();
}

bool TrashImpl::copyToTrash( const TQString& origPath, int trashId, const TQString& fileId )
{
    kdDebug() << k_funcinfo << endl;
    if ( !adaptTrashSize( origPath, trashId ) )
        return false;

    const TQString dest = filesPath( trashId, fileId );
    if ( !copy( origPath, dest ) )
        return false;
    fileAdded();
    return true;
}

bool TrashImpl::copyFromTrash( const TQString& dest, int trashId, const TQString& fileId,
                               const TQString& relativePath, bool overwrite )
{
    TQString src = filesPath( trashId, fileId );
    if ( !relativePath.isEmpty() ) {
        src += '/';
        src += relativePath;
    }
    return copy( src, dest, overwrite );
}

bool TrashImpl::copy( const TQString& src, const TQString& dest, bool overwrite )
{
    return copy( src, dest, overwrite, 0 );
}

bool TrashImpl::copy( const TQString& src, const TQString& dest, bool overwrite,
                      const TDEIO::SlaveBase* cancellationSource )
{
    // tdeio_file's copy() method is quite complex (in order to be fast), let's just call it...
    m_lastErrorCode = 0;
    KURL urlSrc;
    urlSrc.setPath( src );
    KURL urlDest;
    urlDest.setPath( dest );
    kdDebug() << k_funcinfo << "copying " << src << " to " << dest << endl;
    TDEIO::CopyJob* job = TDEIO::copyAs( urlSrc, urlDest, overwrite );
#ifdef TDEIO_COPYJOB_HAS_SETINTERACTIVE
    job->setInteractive( false );
#endif
    connect( job, TQ_SIGNAL( result( TDEIO::Job* ) ),
             this, TQ_SLOT( jobFinished( TDEIO::Job* ) ) );
    m_activeCopyJob = job;
    m_copyCancellationSource = cancellationSource;
    if ( cancellationSource )
        m_copyCancellationTimer.start( 20 );
    tqApp->eventLoop()->enterLoop();
    m_copyCancellationTimer.stop();
    m_activeCopyJob = 0;
    m_copyCancellationSource = 0;

    return m_lastErrorCode == 0;
}

void TrashImpl::checkCopyCancellation()
{
    if ( !m_activeCopyJob || !m_copyCancellationSource ||
         !m_copyCancellationSource->wasKilled() )
        return;

    m_copyCancellationTimer.stop();
    TDEIO::CopyJob* job = m_activeCopyJob;
    m_activeCopyJob = 0;
    job->kill( false );
}

bool TrashImpl::directRename( const TQString& src, const TQString& dest, bool noReplace, int& systemError )
{
    kdDebug() << k_funcinfo << src << " -> " << dest << endl;
    systemError = 0;
    if ( !noReplace ) {
        // Keep the historical rename() permission semantics for legacy jobs:
        // opening parent directories read-only would incorrectly require the
        // caller to have directory read permission as well as write/search.
        if ( ::rename( TQFile::encodeName( src ), TQFile::encodeName( dest ) ) == 0 )
            return true;
        systemError = errno;
        if ( systemError == EXDEV ) {
            error( TDEIO::ERR_UNSUPPORTED_ACTION, TQString::fromLatin1("rename") );
            return false;
        }
        if ( systemError == EACCES || systemError == EPERM )
            error( TDEIO::ERR_ACCESS_DENIED, dest );
        else if ( systemError == ENOENT )
            error( TDEIO::ERR_DOES_NOT_EXIST, src );
        else
            error( TDEIO::ERR_CANNOT_RENAME, src );
        return false;
    }
    const TQCString srcParentEnc = TQFile::encodeName( parentPath( src ) );
    const TQCString destParentEnc = TQFile::encodeName( parentPath( dest ) );
    const TQCString srcNameEnc = TQFile::encodeName( baseName( src ) );
    const TQCString destNameEnc = TQFile::encodeName( baseName( dest ) );
    const int srcDirFd = ::open( srcParentEnc, openRenameDirectoryFlags() );
    if ( srcDirFd < 0 ) {
        systemError = errno;
    } else {
        const int destDirFd = ::open( destParentEnc, openRenameDirectoryFlags() );
        if ( destDirFd < 0 ) {
            systemError = errno;
            ::close( srcDirFd );
        } else {
            const int result = noReplace
                ? renameNoReplace( srcDirFd, srcNameEnc, destDirFd, destNameEnc )
                : ::renameat( srcDirFd, srcNameEnc, destDirFd, destNameEnc );
            if ( result != 0 )
                systemError = errno;
            ::close( destDirFd );
            ::close( srcDirFd );
        }
    }
    if ( systemError != 0 ) {
        if (systemError == EXDEV) {
            error( TDEIO::ERR_UNSUPPORTED_ACTION, TQString::fromLatin1("rename") );
        } else {
            if (systemError == EEXIST) {
                struct stat destStat;
                if ( ::lstat( TQFile::encodeName( dest ), &destStat ) == 0 && S_ISDIR( destStat.st_mode ) )
                    error( TDEIO::ERR_DIR_ALREADY_EXIST, dest );
                else
                    error( TDEIO::ERR_FILE_ALREADY_EXIST, dest );
            } else if (( systemError == EACCES ) || (systemError == EPERM)) {
                error( TDEIO::ERR_ACCESS_DENIED, dest );
            } else if (systemError == EROFS) { // The file is on a read-only filesystem
                error( TDEIO::ERR_CANNOT_DELETE, src );
            } else if (systemError == ENOENT) {
                error( TDEIO::ERR_DOES_NOT_EXIST, src );
            } else if (systemError == ENOSYS || systemError == EINVAL || systemError == ENOTSUP) {
                error( TDEIO::ERR_UNSUPPORTED_ACTION, TQString::fromLatin1("atomic no-replace rename is unavailable") );
            } else {
                error( TDEIO::ERR_CANNOT_RENAME, src );
            }
        }
        return false;
    }
    return true;
}

bool TrashImpl::copyOrMoveViaStage( const TQString& src, const TQString& dest, bool moveSource,
                                    const TDEIO::SlaveBase* cancellationSource )
{
#if !defined(O_DIRECTORY) || !defined(O_NOFOLLOW)
    error( TDEIO::ERR_UNSUPPORTED_ACTION, TQString::fromLatin1("safe staging is unavailable on this platform") );
    return false;
#else
    const TQString destParent = parentPath( dest );
    const TQString destName = baseName( dest );
    if ( destName.isEmpty() || destName == "." || destName == ".." ) {
        error( TDEIO::ERR_CANNOT_RENAME, dest );
        return false;
    }
    const TQCString destParentEnc = TQFile::encodeName( destParent );
    const TQCString destNameEnc = TQFile::encodeName( destName );
    const int destDirFd = ::open( destParentEnc, openRenameDirectoryFlags() );
    if ( destDirFd < 0 ) {
        error( TDEIO::ERR_ACCESS_DENIED, destParent );
        return false;
    }
    struct stat originalParentStat;
    if ( ::fstat( destDirFd, &originalParentStat ) != 0 ) {
        ::close( destDirFd );
        error( TDEIO::ERR_ACCESS_DENIED, destParent );
        return false;
    }

    TQString stageName;
    TQCString stageNameEnc;
    int attempts = 0;
    for ( ; attempts < 16; ++attempts ) {
        TQString stageId;
        if ( !createTrashFileId( stageId ) ) {
            ::close( destDirFd );
            error( TDEIO::ERR_COULD_NOT_WRITE, destParent );
            return false;
        }
        stageName = "." + stageId + ".restore-stage";
        stageNameEnc = TQFile::encodeName( stageName );
        if ( ::mkdirat( destDirFd, stageNameEnc, 0700 ) == 0 )
            break;
        if ( errno != EEXIST ) {
            ::close( destDirFd );
            error( TDEIO::ERR_COULD_NOT_MKDIR, destParent );
            return false;
        }
    }
    if ( attempts == 16 ) {
        ::close( destDirFd );
        error( TDEIO::ERR_COULD_NOT_MKDIR, destParent );
        return false;
    }

    const int stageDirFd = ::openat( destDirFd, stageNameEnc, O_RDONLY | O_DIRECTORY | O_NOFOLLOW );
    if ( stageDirFd < 0 ) {
        (void)::unlinkat( destDirFd, stageNameEnc, AT_REMOVEDIR );
        ::close( destDirFd );
        error( TDEIO::ERR_ACCESS_DENIED, destParent );
        return false;
    }
    struct stat stageStat;
    if ( ::fstat( stageDirFd, &stageStat ) != 0 || stageStat.st_uid != getuid() || (stageStat.st_mode & 0077) ) {
        ::close( stageDirFd );
        (void)::unlinkat( destDirFd, stageNameEnc, AT_REMOVEDIR );
        ::close( destDirFd );
        error( TDEIO::ERR_ACCESS_DENIED, destParent );
        return false;
    }

    const TQString stagePath = destParent + "/" + stageName + "/" + destName;
    bool copied = copy( src, stagePath, false, cancellationSource );
    const bool copyCanceled = !copied && cancellationSource && cancellationSource->wasKilled();
    struct stat currentParentStat;
    struct stat stagedObjectStat;
    if ( copied && ( ::stat( destParentEnc, &currentParentStat ) != 0 ||
                     currentParentStat.st_dev != originalParentStat.st_dev ||
                     currentParentStat.st_ino != originalParentStat.st_ino ||
                     ::fstatat( stageDirFd, destNameEnc, &stagedObjectStat, AT_SYMLINK_NOFOLLOW ) != 0 ) ) {
        copied = false;
        error( TDEIO::ERR_CANNOT_RENAME, dest );
    }

    if ( copied ) {
        int publishResult = -1;
        int publishError = 0;
        bool canceledBeforePublish = false;
        if ( cancellationSource ) {
            // Make the final cancellation check and publication one commit
            // point. A SIGTERM arriving after the check is observed only
            // after the complete staged object has been published.
            ScopedSignalMask signalMask( SIGTERM );
            if ( !signalMask.isActive() ) {
                publishError = errno;
            } else {
                if ( cancellationSource->wasKilled() ) {
                    canceledBeforePublish = true;
                    publishError = ECANCELED;
                } else {
                    publishResult = renameNoReplace( stageDirFd, destNameEnc,
                                                     destDirFd, destNameEnc );
                    if ( publishResult != 0 )
                        publishError = errno;
                }
            }
        } else {
            publishResult = renameNoReplace( stageDirFd, destNameEnc,
                                             destDirFd, destNameEnc );
            if ( publishResult != 0 )
                publishError = errno;
        }
        if ( publishResult != 0 ) {
            if ( canceledBeforePublish ) {
                error( TDEIO::ERR_USER_CANCELED, dest );
            } else if ( publishError == EEXIST ) {
                struct stat destStat;
                if ( ::fstatat( destDirFd, destNameEnc, &destStat, AT_SYMLINK_NOFOLLOW ) == 0 && S_ISDIR( destStat.st_mode ) )
                    error( TDEIO::ERR_DIR_ALREADY_EXIST, dest );
                else
                    error( TDEIO::ERR_FILE_ALREADY_EXIST, dest );
            } else if ( publishError == ENOSYS || publishError == EINVAL || publishError == ENOTSUP ) {
                error( TDEIO::ERR_UNSUPPORTED_ACTION, TQString::fromLatin1("atomic no-replace publication is unavailable") );
            } else if ( publishError == EACCES || publishError == EPERM ) {
                error( TDEIO::ERR_ACCESS_DENIED, dest );
            } else {
                error( TDEIO::ERR_CANNOT_RENAME, dest );
            }
            copied = false;
        }
    }

    if ( !copied ) {
        if ( copyCanceled ) {
            // CopyJob::kill(false) reports cancellation before its slave
            // worker is necessarily gone. Renaming the stage prevents new
            // path-based writes through the original staging path; retain it
            // for later manual cleanup rather than racing an active writer.
            TQCString quarantineName;
            if ( quarantineCanceledStage( destDirFd, stageNameEnc, quarantineName ) ) {
                kdWarning() << "Canceled Restore staging retained at " << destParent << "/"
                            << quarantineName.data() << endl;
            } else {
                const int quarantineError = errno ? errno : EIO;
                kdWarning() << "Unable to quarantine canceled Restore staging path " << destParent << "/"
                            << stageName << "; staging remains in place: "
                            << strerror( quarantineError ) << endl;
            }
        } else {
            // A non-canceled CopyJob has completed before this point, or the
            // copy completed before cancellation was observed at commit.
            (void)removeTreeAt( destDirFd, stageNameEnc );
        }
    } else {
        (void)::unlinkat( destDirFd, stageNameEnc, AT_REMOVEDIR );
    }
    ::close( stageDirFd );
    ::close( destDirFd );
    if ( !copied )
        return false;

    if ( moveSource ) {
        struct stat sourceStat;
        if ( ::lstat( TQFile::encodeName( src ), &sourceStat ) != 0 ||
             !synchronousDel( src, true, S_ISDIR( sourceStat.st_mode ) ) )
            return false;
    }

    KDirNotify_stub allDirNotify( "*", "KDirNotify*" );
    KURL urlDest;
    urlDest.setPath( dest );
    urlDest.setPath( urlDest.directory() );
    allDirNotify.FilesAdded( urlDest );
    return true;
#endif
}

#if 0
bool TrashImpl::mkdir( int trashId, const TQString& fileId, int permissions )
{
    const TQString path = filesPath( trashId, fileId );
    if ( ::mkdir( TQFile::encodeName( path ), permissions ) != 0 ) {
        if ( errno == EACCES ) {
            error( TDEIO::ERR_ACCESS_DENIED, path );
            return false;
        } else if ( errno == ENOSPC ) {
            error( TDEIO::ERR_DISK_FULL, path );
            return false;
        } else {
            error( TDEIO::ERR_COULD_NOT_MKDIR, path );
            return false;
        }
    } else {
        if ( permissions != -1 )
            ::chmod( TQFile::encodeName( path ), permissions );
    }
    return true;
}
#endif

bool TrashImpl::del( int trashId, const TQString& fileId )
{
    TQString info = infoPath(trashId, fileId);
    TQString file = filesPath(trashId, fileId);

    TQCString info_c = TQFile::encodeName(info);

    KDE_struct_stat buff;
    if ( KDE_lstat( info_c.data(), &buff ) == -1 ) {
        if ( errno == EACCES )
            error( TDEIO::ERR_ACCESS_DENIED, file );
        else
            error( TDEIO::ERR_DOES_NOT_EXIST, file );
        return false;
    }

    KDE_struct_stat fileStat;
    if ( KDE_lstat( TQFile::encodeName( file ), &fileStat ) == -1 ) {
        error( errno == EACCES ? TDEIO::ERR_ACCESS_DENIED : TDEIO::ERR_DOES_NOT_EXIST, file );
        return false;
    }
    // isDir() follows symlinks. Only chmod recursively when the stored object
    // itself is a directory; deleting a link to a directory must not touch its
    // target.
    if ( !synchronousDel( file, true, S_ISDIR( fileStat.st_mode ) ) )
        return false;

    TQFile::remove( info );
    fileRemoved();
    return true;
}

bool TrashImpl::synchronousDel( const TQString& path, bool setLastErrorCode, bool isDir )
{
    const int oldErrorCode = m_lastErrorCode;
    const TQString oldErrorMsg = m_lastErrorMessage;
    KURL url;
    url.setPath( path );

    // First ensure that all dirs have u+w permissions,
    // otherwise we won't be able to delete files in them (#130780).
    if ( isDir ) {
        kdDebug() << k_funcinfo << "chmod'ing " << url << endl;
        KFileItem fileItem( url, "inode/directory", KFileItem::Unknown );
        KFileItemList fileItemList;
        fileItemList.append( &fileItem );
        TDEIO::ChmodJob* chmodJob = TDEIO::chmod( fileItemList, 0200, 0200, TQString::null, TQString::null, true /*recursive*/, false /*showProgressInfo*/ );
        connect( chmodJob, TQ_SIGNAL( result(TDEIO::Job *) ),
                 this, TQ_SLOT( jobFinished(TDEIO::Job *) ) );
        tqApp->eventLoop()->enterLoop();
    }

    kdDebug() << k_funcinfo << "deleting " << url << endl;
    TDEIO::DeleteJob *job = TDEIO::del( url, false, false );
    connect( job, TQ_SIGNAL( result(TDEIO::Job *) ),
             this, TQ_SLOT( jobFinished(TDEIO::Job *) ) );
    tqApp->eventLoop()->enterLoop();
    bool ok = m_lastErrorCode == 0;
    if ( !setLastErrorCode ) {
        m_lastErrorCode = oldErrorCode;
        m_lastErrorMessage = oldErrorMsg;
    }
    return ok;
}

bool TrashImpl::emptyTrash()
{
    kdDebug() << k_funcinfo << endl;
    // The naive implementation "delete info and files in every trash directory"
    // breaks when deleted directories contain files owned by other users.
    // We need to ensure that the .trashinfo file is only removed when the
    // corresponding files could indeed be removed.

    // Snapshot the mount enumeration before locking. list() rescans mount
    // points; doing that under the locks could add a newly mounted Trash that
    // was never part of this lock set. A later Empty Trash invocation will see
    // that volume.
    scanTrashDirectories();
    const TrashDirMap snapshot = m_trashDirectories;
    std::vector<TrashLockTarget> targets;
    TrashDirMap lockedDirectories;
    std::vector<int> lockFds;
    for ( TrashDirMap::const_iterator dir = snapshot.begin(); dir != snapshot.end(); ++dir ) {
        TrashLockTarget target;
        target.trashId = dir.key();
        target.path = dir.data();
        target.lockUnavailable = false;
        const TQCString infoPath = TQFile::encodeName( target.path + "/info" );
#if defined(O_DIRECTORY) && defined(O_NOFOLLOW)
        target.fd = ::open( infoPath, O_RDONLY | O_DIRECTORY | O_NOFOLLOW );
#else
        target.fd = -1;
        target.lockUnavailable = true;
#endif
        struct stat opened, named;
#if defined(O_DIRECTORY) && defined(O_NOFOLLOW)
        if ( target.fd < 0 || ::fstat( target.fd, &opened ) != 0 ||
             ::lstat( infoPath, &named ) != 0 || !S_ISDIR( opened.st_mode ) ||
             !S_ISDIR( named.st_mode ) || opened.st_uid != getuid() ||
             named.st_uid != getuid() || (opened.st_mode & 0022) ||
             (named.st_mode & 0022) || opened.st_dev != named.st_dev ||
             opened.st_ino != named.st_ino ) {
            if ( target.fd >= 0 ) ::close( target.fd );
            for ( std::vector<int>::reverse_iterator fd = lockFds.rbegin(); fd != lockFds.rend(); ++fd ) {
                (void)::flock( *fd, LOCK_UN );
                ::close( *fd );
            }
            for ( std::vector<TrashLockTarget>::iterator fd = targets.begin(); fd != targets.end(); ++fd )
                if ( fd->fd >= 0 ) ::close( fd->fd );
            error( TDEIO::ERR_ACCESS_DENIED, target.path );
            return false;
        }
#else
        // Preserve the pre-lock Empty Trash behavior where directory handles
        // cannot be acquired. Conditional operations remain unavailable there.
        if ( ::stat( infoPath, &named ) != 0 || !S_ISDIR( named.st_mode ) ) {
            error( TDEIO::ERR_ACCESS_DENIED, target.path );
            return false;
        }
        opened = named;
#endif
        target.device = opened.st_dev;
        target.inode = opened.st_ino;
        targets.push_back( target );
    }

    std::sort( targets.begin(), targets.end(), trashLockTargetLess );
    dev_t previousDevice = 0;
    ino_t previousInode = 0;
    bool havePrevious = false;
    for ( std::vector<TrashLockTarget>::iterator target = targets.begin(); target != targets.end(); ++target ) {
        // Mount aliases can enumerate the same info directory more than once.
        // One flock on that inode protects all aliases; avoid self-deadlock by
        // never opening/locking the same inode twice in this process.
        if ( havePrevious && target->device == previousDevice && target->inode == previousInode ) {
            ::close( target->fd );
            target->fd = -1;
            continue;
        }
        if ( target->lockUnavailable ) {
            lockedDirectories.insert( target->trashId, target->path );
            previousDevice = target->device;
            previousInode = target->inode;
            havePrevious = true;
            continue;
        }
        int lockResult;
        do { lockResult = ::flock( target->fd, LOCK_EX ); }
        while ( lockResult != 0 && errno == EINTR );
        if ( lockResult != 0 && directoryLockUnsupported( errno ) ) {
            // Legacy Empty Trash historically ran without interprocess locks.
            // Keep that behavior on filesystems without directory flock; all
            // conditional operations still require a real OperationLock.
            ::close( target->fd );
            target->fd = -1;
            target->lockUnavailable = true;
            lockedDirectories.insert( target->trashId, target->path );
            previousDevice = target->device;
            previousInode = target->inode;
            havePrevious = true;
            continue;
        }
        struct stat named;
        const TQCString infoPath = TQFile::encodeName( target->path + "/info" );
        if ( lockResult != 0 || ::lstat( infoPath, &named ) != 0 ||
             named.st_dev != target->device || named.st_ino != target->inode ) {
            if ( lockResult == 0 ) (void)::flock( target->fd, LOCK_UN );
            ::close( target->fd );
            target->fd = -1;
            for ( std::vector<int>::reverse_iterator fd = lockFds.rbegin(); fd != lockFds.rend(); ++fd ) {
                (void)::flock( *fd, LOCK_UN );
                ::close( *fd );
            }
            for ( std::vector<TrashLockTarget>::iterator fd = target + 1; fd != targets.end(); ++fd )
                if ( fd->fd >= 0 ) ::close( fd->fd );
            error( TDEIO::ERR_ACCESS_DENIED, target->path );
            return false;
        }
        lockFds.push_back( target->fd );
        lockedDirectories.insert( target->trashId, target->path );
        previousDevice = target->device;
        previousInode = target->inode;
        havePrevious = true;
    }

    // This overload only enumerates the roots in our locked snapshot and does
    // not refresh the mount list while the lock set is held.
    const TrashedFileInfoList fileInfoList = list( lockedDirectories );

    TrashedFileInfoList::const_iterator it = fileInfoList.begin();
    const TrashedFileInfoList::const_iterator end = fileInfoList.end();
    for ( ; it != end ; ++it ) {
        const TrashedFileInfo& info = *it;
        const TQString filesPath = info.physicalPath;
        KDE_struct_stat filesStat;
        const bool isDirectory = KDE_lstat( TQFile::encodeName( filesPath ), &filesStat ) == 0 && S_ISDIR( filesStat.st_mode );
        if ( synchronousDel( filesPath, true, isDirectory ) ) {
            TQFile::remove( infoPath( info.trashId, info.fileId ) );
        } // else error code is set
    }
    fileRemoved();

    for ( std::vector<int>::reverse_iterator fd = lockFds.rbegin(); fd != lockFds.rend(); ++fd ) {
        (void)::flock( *fd, LOCK_UN );
        ::close( *fd );
    }

    return m_lastErrorCode == 0;
}

TrashImpl::TrashedFileInfoList TrashImpl::list()
{
    // Here we scan for trash directories unconditionally. This allows
    // noticing plugged-in [e.g. removeable] devices, or new mounts etc.
    scanTrashDirectories();

    return list( m_trashDirectories );
}

TrashImpl::TrashedFileInfoList TrashImpl::listForDisplay()
{
    // Like list(), notice newly mounted trash directories before presenting
    // the view. Only this UI-facing path retains entries with unavailable
    // metadata; Empty Trash and size policies keep the historical filtering.
    scanTrashDirectories();
    return list( m_trashDirectories, true );
}

TrashImpl::TrashedFileInfoList TrashImpl::list( const TrashDirMap& trashDirectories,
                                                bool includeUnavailableIdentity )
{
    TrashedFileInfoList lst;
    // For each known trash directory...
    TrashDirMap::const_iterator it = trashDirectories.begin();
    for ( ; it != trashDirectories.end() ; ++it ) {
        const int trashId = it.key();
        TQString infoPath = it.data();
        infoPath += "/info";
        // Code taken from tdeio_file
        TQStrList entryNames = listDir( infoPath );
        //char path_buffer[PATH_MAX];
        //getcwd(path_buffer, PATH_MAX - 1);
        //if ( chdir( infoPathEnc ) )
        //    continue;
        TQStrListIterator entryIt( entryNames );
        for (; entryIt.current(); ++entryIt) {
            TQString fileName = TQFile::decodeName( *entryIt );
            if ( fileName == "." || fileName == ".." )
                continue;
            if ( !fileName.endsWith( ".trashinfo" ) ) {
                kdWarning() << "Invalid info file found in " << infoPath << " : " << fileName << endl;
                continue;
            }
            fileName.truncate( fileName.length() - 10 );

            TrashedFileInfo info;
            if ( infoForFile( trashId, fileName, info ) ||
                 ( includeUnavailableIdentity &&
                   info.identityStatus == TrashedFileInfo::IdentityUnavailable ) )
                lst << info;
        }
    }
    return lst;
}

// Returns the entries in a given directory - including "." and ".."
TQStrList TrashImpl::listDir( const TQString& physicalPath )
{
    const TQCString physicalPathEnc = TQFile::encodeName( physicalPath );
    kdDebug() << k_funcinfo << "listing " << physicalPath << endl;
    TQStrList entryNames;
    DIR *dp = opendir( physicalPathEnc );
    if ( !dp )
        return entryNames;
    KDE_struct_dirent *ep;
    while ( ( ep = KDE_readdir( dp ) ) != nullptr )
        entryNames.append( ep->d_name );
    closedir( dp );
    return entryNames;
}

bool TrashImpl::infoForFile( int trashId, const TQString& fileId, TrashedFileInfo& info )
{
    kdDebug() << k_funcinfo << trashId << " " << fileId << endl;
    info.trashId = trashId; // easy :)
    info.fileId = fileId; // equally easy
    info.physicalPath = filesPath( trashId, fileId );
    info.origPath = TQString::null;
    info.deletionDate = TQDateTime();
    info.stableIdentity = TQString::null;
    info.hasStableIdentity = false;
    info.identityStatus = TrashedFileInfo::IdentityUnavailable;
    return readInfoFile( infoPath( trashId, fileId ), info, trashId );
}

bool TrashImpl::readInfoFile( const TQString& infoPath, TrashedFileInfo& info, int trashId )
{
    info.origPath = TQString::null;
    info.deletionDate = TQDateTime();
    info.hasStableIdentity = false;
    info.stableIdentity = TQString::null;
    info.identityStatus = TrashedFileInfo::IdentityUnavailable;
    TQString rawIdentity;
    unsigned int identityOccurrences = 0;
    bool safeForLegacyRead = false;
    const StableIdentityReadResult identityReadResult =
        readStableIdentityField( infoPath, rawIdentity, identityOccurrences, safeForLegacyRead );
    if ( !safeForLegacyRead ) {
        error( TDEIO::ERR_CANNOT_OPEN_FOR_READING, infoPath );
        return false;
    }
    TDESimpleConfig cfg( infoPath, true );
    if ( !cfg.hasGroup( "Trash Info" ) ) {
        error( TDEIO::ERR_CANNOT_OPEN_FOR_READING, infoPath );
        return false;
    }
    cfg.setGroup( "Trash Info" );
    const TQString storedIdentity = cfg.readEntry( "X-TDE-Identity" );
    const bool configHasIdentity = cfg.hasKey( "X-TDE-Identity" );
    if ( identityReadResult == StableIdentityReadUnavailable ) {
        // Keep conventional Path/DeletionDate handling available for older
        // clients, but never report a failed identity verification as absent.
        info.identityStatus = TrashedFileInfo::IdentityUnavailable;
    } else if ( identityOccurrences == 0 && !configHasIdentity ) {
        info.identityStatus = TrashedFileInfo::IdentityAbsent;
    } else if ( identityOccurrences == 1 && configHasIdentity &&
                rawIdentity == storedIdentity && stableIdentityMatchesFileId( storedIdentity, info.fileId ) ) {
        info.stableIdentity = storedIdentity;
        info.hasStableIdentity = true;
        info.identityStatus = TrashedFileInfo::IdentityValid;
    } else {
        info.identityStatus = TrashedFileInfo::IdentityInvalid;
    }
    info.origPath = KURL::decode_string( cfg.readEntry( "Path" ), m_mibEnum );
    if ( info.origPath.isEmpty() ) {
        info.identityStatus = TrashedFileInfo::IdentityUnavailable;
        return false; // path is mandatory...
    }
    if ( trashId == 0 )
        Q_ASSERT( info.origPath[0] == '/' );
    else {
        const TQString topdir = topDirectoryPath( trashId ); // includes trailing slash
        info.origPath.prepend( topdir );
    }
    TQString line = cfg.readEntry( "DeletionDate" );
    if ( !line.isEmpty() ) {
        info.deletionDate = TQDateTime::fromString( line, TQt::ISODate );
    }
    return true;
}

bool TrashImpl::hasUniqueStableIdentity( int trashId, const TQString& fileId, const TQString& identity )
{
    if ( !stableIdentityMatchesFileId( identity, fileId ) )
        return false;

    TQString storedIdentity;
    unsigned int occurrences = 0;
    bool safeForLegacyRead = false;
    if ( readStableIdentityField( infoPath( trashId, fileId ), storedIdentity,
                                  occurrences, safeForLegacyRead ) != StableIdentityReadAvailable )
        return false;
    return occurrences == 1 && storedIdentity == identity;
}

TQString TrashImpl::physicalPath( int trashId, const TQString& fileId, const TQString& relativePath )
{
    TQString filePath = filesPath( trashId, fileId );
    if ( !relativePath.isEmpty() ) {
        filePath += "/";
        filePath += relativePath;
    }
    return filePath;
}

void TrashImpl::error( int e, const TQString& s )
{
    if ( e )
        kdDebug() << k_funcinfo << e << " " << s << endl;
    m_lastErrorCode = e;
    m_lastErrorMessage = s;
}

bool TrashImpl::isEmpty() const
{
    // For each known trash directory...
    if ( !m_trashDirectoriesScanned )
        scanTrashDirectories();
    TrashDirMap::const_iterator it = m_trashDirectories.begin();
    for ( ; it != m_trashDirectories.end() ; ++it ) {
        TQString infoPath = it.data();
        infoPath += "/info";

        DIR *dp = opendir( TQFile::encodeName( infoPath ) );
        if ( dp )
        {
            struct dirent *ep;
            ep = readdir( dp );
            ep = readdir( dp ); // ignore '.' and '..' dirent
            ep = readdir( dp ); // look for third file
            closedir( dp );
            if ( ep ) {
                //kdDebug() << ep->d_name << " in " << infoPath << " -> not empty" << endl;
                return false; // not empty
            }
        }
    }
    return true;
}

void TrashImpl::fileAdded()
{
    m_config.setGroup( "Status" );
    m_config.writeEntry( "Empty", false );
    m_config.sync();
    // The apps showing the trash (e.g. kdesktop) will be notified
    // of this change when KDirNotify::FilesAdded("trash:/") is emitted,
    // which will be done by the job soon after this.
}

void TrashImpl::fileRemoved()
{
    if ( isEmpty() ) {
        m_config.setGroup( "Status" );
        m_config.writeEntry( "Empty", true );
        m_config.sync();
    }
    // The apps showing the trash (e.g. kdesktop) will be notified
    // of this change when KDirNotify::FilesRemoved(...) is emitted,
    // which will be done by the job soon after this.
}

int TrashImpl::findTrashDirectory( const TQString& origPath )
{
    kdDebug() << k_funcinfo << origPath << endl;
    // First check if same device as $HOME, then we use the home trash right away.
    KDE_struct_stat buff;
    if ( KDE_lstat( TQFile::encodeName( origPath ), &buff ) == 0
         && buff.st_dev == m_homeDevice )
        return 0;

    TQString mountPoint = TDEIO::findPathMountPoint( origPath );
    const TQString trashDir = trashForMountPoint( mountPoint, true );
    kdDebug() << "mountPoint=" << mountPoint << " trashDir=" << trashDir << endl;
    if ( trashDir.isEmpty() )
        return 0; // no trash available on partition
    int id = idForTrashDirectory( trashDir );
    if ( id > -1 ) {
        kdDebug() << " known with id " << id << endl;
        return id;
    }
    // new trash dir found, register it
    // but we need stability in the trash IDs, so that restoring or asking
    // for properties works even tdeio_trash gets killed because idle.
#if 0
    kdDebug() << k_funcinfo << "found " << trashDir << endl;
    m_trashDirectories.insert( ++m_lastId, trashDir );
    if ( !mountPoint.endsWith( "/" ) )
        mountPoint += '/';
    m_topDirectories.insert( m_lastId, mountPoint );
    return m_lastId;
#endif
    scanTrashDirectories();
    return idForTrashDirectory( trashDir );
}

void TrashImpl::scanTrashDirectories() const
{
    const KMountPoint::List lst = KMountPoint::currentMountPoints();
    for ( KMountPoint::List::ConstIterator it = lst.begin() ; it != lst.end() ; ++it ) {
        const TQCString str = (*it)->mountType().latin1();
        // Skip pseudo-filesystems, there's no chance we'll find a .Trash on them :)
        // ## Maybe we should also skip readonly filesystems
        if ( str != "proc" && str != "devfs" && str != "usbdevfs" &&
             str != "sysfs" && str != "devpts" && str != "subfs" /* #96259 */ &&
             str != "autofs" /* #101116 */ ) {
            TQString topdir = (*it)->mountPoint();
            TQString trashDir = trashForMountPoint( topdir, false );
            if ( !trashDir.isEmpty() ) {
                // OK, trashDir is a valid trash directory. Ensure it's registered.
                int trashId = idForTrashDirectory( trashDir );
                if ( trashId == -1 ) {
                    // new trash dir found, register it
                    m_trashDirectories.insert( ++m_lastId, trashDir );
                    kdDebug() << k_funcinfo << "found " << trashDir << " gave it id " << m_lastId << endl;
                    if ( !topdir.endsWith( "/" ) )
                        topdir += '/';
                    m_topDirectories.insert( m_lastId, topdir );
                }
            }
        }
    }
    m_trashDirectoriesScanned = true;
}

TrashImpl::TrashDirMap TrashImpl::trashDirectories() const
{
    if ( !m_trashDirectoriesScanned )
        scanTrashDirectories();
    return m_trashDirectories;
}

TrashImpl::TrashDirMap TrashImpl::topDirectories() const
{
    if ( !m_trashDirectoriesScanned )
        scanTrashDirectories();
    return m_topDirectories;
}

TQString TrashImpl::trashForMountPoint( const TQString& topdir, bool createIfNeeded ) const
{
    // (1) Administrator-created $topdir/.Trash directory

    const TQString rootTrashDir = topdir + "/.Trash";
    const TQCString rootTrashDir_c = TQFile::encodeName( rootTrashDir );
    // Can't use TQFileInfo here since we need to test for the sticky bit
    uid_t uid = getuid();
    KDE_struct_stat buff;
    const uint requiredBits = S_ISVTX; // Sticky bit required
    if ( KDE_lstat( rootTrashDir_c, &buff ) == 0 ) {
        if ( (S_ISDIR(buff.st_mode)) // must be a dir
             && (!S_ISLNK(buff.st_mode)) // not a symlink
             && ((buff.st_mode & requiredBits) == requiredBits)
             && (::access(rootTrashDir_c, W_OK))
            ) {
            const TQString trashDir = rootTrashDir + "/" + TQString::number( uid );
            const TQCString trashDir_c = TQFile::encodeName( trashDir );
            if ( KDE_lstat( trashDir_c, &buff ) == 0 ) {
                if ( (buff.st_uid == uid) // must be owned by user
                     && (S_ISDIR(buff.st_mode)) // must be a dir
                     && (!S_ISLNK(buff.st_mode)) // not a symlink
                     && (buff.st_mode & 0777) == 0700 ) { // rwx for user
                    return trashDir;
                }
                kdDebug() << "Directory " << trashDir << " exists but didn't pass the security checks, can't use it" << endl;
            }
            else if ( createIfNeeded && initTrashDirectory( trashDir_c ) ) {
                return trashDir;
            }
        } else {
            kdDebug() << "Root trash dir " << rootTrashDir << " exists but didn't pass the security checks, can't use it" << endl;
        }
    }

    // (2) $topdir/.Trash-$uid
    const TQString trashDir = topdir + "/.Trash-" + TQString::number( uid );
    const TQCString trashDir_c = TQFile::encodeName( trashDir );
    if ( KDE_lstat( trashDir_c, &buff ) == 0 )
    {
        if ( (buff.st_uid == uid) // must be owned by user
             && (S_ISDIR(buff.st_mode)) // must be a dir
             && (!S_ISLNK(buff.st_mode)) // not a symlink
             && ((buff.st_mode & 0777) == 0700) ) { // rwx for user, ------ for group and others

            if ( checkTrashSubdirs( trashDir_c ) )
            return trashDir;
        }
        kdDebug() << "Directory " << trashDir << " exists but didn't pass the security checks, can't use it" << endl;
        // Exists, but not useable
        return TQString::null;
    }
    if ( createIfNeeded && initTrashDirectory( trashDir_c ) ) {
        return trashDir;
    }
    return TQString::null;
}

int TrashImpl::idForTrashDirectory( const TQString& trashDir ) const
{
    // If this is too slow we can always use a reverse map...
    TrashDirMap::ConstIterator it = m_trashDirectories.begin();
    for ( ; it != m_trashDirectories.end() ; ++it ) {
        if ( it.data() == trashDir ) {
            return it.key();
        }
    }
    return -1;
}

bool TrashImpl::initTrashDirectory( const TQCString& trashDir_c ) const
{
    if ( ::mkdir( trashDir_c, 0700 ) != 0 )
        return false;
    // This trash dir will be useable only if the directory is owned by user.
    // In theory this is the case, but not on e.g. USB keys...
    uid_t uid = getuid();
    KDE_struct_stat buff;
    if ( KDE_lstat( trashDir_c, &buff ) != 0 )
        return false; // huh?
    if ( (buff.st_uid == uid) // must be owned by user
         && ((buff.st_mode & 0777) == 0700) ) { // rwx for user, --- for group and others

        return checkTrashSubdirs( trashDir_c );

    } else {
        kdDebug() << trashDir_c << " just created, by it doesn't have the right permissions, must be a FAT partition. Removing it again." << endl;
        // Not good, e.g. USB key. Delete again.
        // I'm paranoid, it would be better to find a solution that allows
        // to trash directly onto the USB key, but I don't see how that would
        // pass the security checks. It would also make the USB key appears as
        // empty when it's in fact full...
        ::rmdir( trashDir_c );
        return false;
    }
    return true;
}

bool TrashImpl::checkTrashSubdirs( const TQCString& trashDir_c ) const
{
    // testDir currently works with a TQString - ## optimize
    TQString trashDir = TQFile::decodeName( trashDir_c );
    const TQString info = trashDir + "/info";
    if ( testDir( info ) != 0 )
        return false;
    const TQString files = trashDir + "/files";
    if ( testDir( files ) != 0 )
        return false;
    return true;
}

TQString TrashImpl::trashDirectoryPath( int trashId ) const
{
    // Never scanned for trash dirs? (This can happen after killing tdeio_trash
    // and reusing a directory listing from the earlier instance.)
    if ( !m_trashDirectoriesScanned )
        scanTrashDirectories();
    Q_ASSERT( m_trashDirectories.contains( trashId ) );
    return m_trashDirectories[trashId];
}

TQString TrashImpl::topDirectoryPath( int trashId ) const
{
    if ( !m_trashDirectoriesScanned )
        scanTrashDirectories();
    assert( trashId != 0 );
    Q_ASSERT( m_topDirectories.contains( trashId ) );
    return m_topDirectories[trashId];
}

// Helper method. Creates a URL with the format trash:/trashid-fileid or
// trash:/trashid-fileid/relativePath/To/File for a file inside a trashed directory.
KURL TrashImpl::makeURL( int trashId, const TQString& fileId, const TQString& relativePath )
{
    KURL url;
    url.setProtocol( "trash" );
    TQString path = "/";
    path += TQString::number( trashId );
    path += '-';
    path += fileId;
    if ( !relativePath.isEmpty() ) {
        path += '/';
        path += relativePath;
    }
    url.setPath( path );
    return url;
}

// Helper method. Parses a trash URL with the URL scheme defined in makeURL.
// The trash:/ URL itself isn't parsed here, must be caught by the caller before hand.
bool TrashImpl::parseURL( const KURL& url, int& trashId, TQString& fileId, TQString& relativePath )
{
    if ( url.protocol() != "trash" )
        return false;
    const TQString path = url.path();
    if ( path.isEmpty() )
        return false;
    int start = 0;
    if ( path[0] == '/' ) // always true I hope
        start = 1;
    int slashPos = path.find( '-', 0 ); // don't match leading slash
    if ( slashPos <= 0 )
        return false;
    bool ok = false;
    trashId = path.mid( start, slashPos - start ).toInt( &ok );
    if ( !ok )
        return false;
    start = slashPos + 1;
    slashPos = path.find( '/', start );
    if ( slashPos <= 0 ) {
        fileId = path.mid( start );
        relativePath = TQString::null;
        return true;
    }
    fileId = path.mid( start, slashPos - start );
    relativePath = path.mid( slashPos + 1 );
    return true;
}

bool TrashImpl::adaptTrashSize( const TQString& origPath, int trashId )
{
    TDEConfig config( "trashrc" );

    const TQString trashPath = trashDirectoryPath( trashId );
    config.setGroup( trashPath );

    bool useTimeLimit = config.readBoolEntry( "UseTimeLimit", false );
    bool useSizeLimit = config.readBoolEntry( "UseSizeLimit", true );
		int  sizeLimitType = config.readNumEntry( "SizeLimitType", TrashConstant::SIZE_LIMIT_PERCENT );
    double percent = config.readDoubleNumEntry( "Percent", 10 );
		double fixedSize = config.readDoubleNumEntry( "FixedSize", 500 );
		int fixedSizeUnit = config.readNumEntry( "FixedSizeUnit", TrashConstant::SIZE_ID_MB );
    int actionType = config.readNumEntry( "LimitReachedAction", TrashConstant::ACTION_WARNING );

    if ( useTimeLimit ) { // delete all files in trash older than X days
        const int maxDays = config.readNumEntry( "Days", 32000 );
        const TQDateTime currentDate = TQDateTime::currentDateTime();

        // The caller holds the lock for trashId. Keep this operation on the
        // mount enumeration captured when that lock was resolved; a fresh
        // scan here could remap trashIds after a volume change and prune an
        // entry from a different, unlocked Trash directory.
        const TrashedFileInfoList trashedFiles = list( m_trashDirectories );
        for ( uint i = 0; i < trashedFiles.count(); ++i ) {
            struct TrashedFileInfo info = trashedFiles[ i ];
            if ( info.trashId != trashId )
                continue;

            if ( info.deletionDate.daysTo( currentDate ) > maxDays )
              del( info.trashId, info.fileId );
        }
    }

    if ( useSizeLimit ) { // check if size limit exceeded
        // calculate size of the files to be put into the trash
        unsigned long additionalSize = DiscSpaceUtil::sizeOfPath( origPath );
        TQString trashPathName = trashPath + "/files/";
        DiscSpaceUtil util( trashPathName );
        unsigned long requiredTrashSpace = util.sizeOfPath(trashPathName) + additionalSize;
        unsigned long trashLimit = 0;
        if ( sizeLimitType == TrashConstant::SIZE_LIMIT_PERCENT)
        {
        	trashLimit = (unsigned long)(1024 * percent * util.size() / 100.0);
        }
        else if ( sizeLimitType == TrashConstant::SIZE_LIMIT_FIXED)
        {
        	double trashLimitTemp = fixedSize;
        	while (fixedSizeUnit > TrashConstant::SIZE_ID_B)
					{
						trashLimitTemp *= 1024;
						--fixedSizeUnit;
					}
	        trashLimit = (unsigned long)trashLimitTemp;
        }
        if ( additionalSize > trashLimit ) {
					m_lastErrorCode = TDEIO::ERR_SLAVE_DEFINED;
					m_lastErrorMessage = i18n( "The file '%1' is bigger than the '%2' trash bin size.\n"
					                           "It cannot be trashed." ).arg(origPath).arg(util.mountPoint());
					return false;
        } else if ( requiredTrashSpace > trashLimit ) {
            if ( actionType == TrashConstant::ACTION_WARNING ) { // warn the user only
                m_lastErrorCode = TDEIO::ERR_SLAVE_DEFINED;
                m_lastErrorMessage = i18n( "There is not enough space left in trash folder '%1'.\n"
                                           "The file cannot be trashed. Clean the trash manually and try again.")
                                           .arg(util.mountPoint());
                return false;
            } else {
                TQDir dir( trashPath + "/files" );
                const TQFileInfoList *infos = nullptr;
                if ( actionType == TrashConstant::ACTION_DELETE_OLDEST )  // delete oldest files first
                    infos = dir.entryInfoList( TQDir::Files | TQDir::Dirs, TQDir::Time | TQDir::Reversed );
                else if ( actionType == TrashConstant::ACTION_DELETE_BIGGEST ) // delete biggest files first
                    infos = dir.entryInfoList( TQDir::Files | TQDir::Dirs, TQDir::Size );
                else {
                    tqWarning( "<TrashImpl::adaptTrashSize> Should never happen!" );
                    return false;
                }

                TQFileInfoListIterator it( *infos );
                TQFileInfo *info;
                bool deleteFurther = true;
                while ( (info = it.current()) != nullptr && deleteFurther ) {
                    if ( info->fileName() != "." && info->fileName() != ".." ) {
                        del( trashId, info->fileName() ); // delete trashed file
                        if ( (util.sizeOfPath(trashPathName) + additionalSize) < trashLimit ) // check whether we have enough space now
                            deleteFurther = false;
                    }
                    ++it;
                }
            }
        }
    }

    return true;
}

void TrashImpl::resizeTrash(int trashId)
{
	OperationLock lock( *this, trashId );
	if ( !lock.canProceedLegacy() ) {
		error( TDEIO::ERR_ACCESS_DENIED, trashDirectoryPath( trashId ) );
		return;
	}
	TDEConfig config("trashrc");
	const TQString trashPath = trashDirectoryPath(trashId);
	config.setGroup(trashPath);

	bool useTimeLimit = config.readBoolEntry("UseTimeLimit", false);
	bool useSizeLimit = config.readBoolEntry("UseSizeLimit", true);
	int  sizeLimitType = config.readNumEntry("SizeLimitType", TrashConstant::SIZE_LIMIT_PERCENT);
	double percent = config.readDoubleNumEntry("Percent", 10);
	double fixedSize = config.readDoubleNumEntry("FixedSize", 500);
	int fixedSizeUnit = config.readNumEntry("FixedSizeUnit", TrashConstant::SIZE_ID_MB);
	int actionType = config.readNumEntry("LimitReachedAction", 0);

	if (useTimeLimit)
	{
		// delete all files in trash older than X days
		const int maxDays = config.readNumEntry("Days", 32000);
		const TQDateTime currentDate = TQDateTime::currentDateTime();
		// resizeTrash holds this Trash's lock; do not refresh the mount map
		// midway through the operation and accidentally address an unlocked
		// directory after trashId remapping.
		const TrashedFileInfoList trashedFiles = list( m_trashDirectories );
		for (uint i = 0; i < trashedFiles.count(); ++i)
		{
			struct TrashedFileInfo info = trashedFiles[ i ];
			if (info.trashId != trashId)
			{
				continue;
			}
			if (info.deletionDate.daysTo(currentDate) > maxDays)
			{
				del(info.trashId, info.fileId);
			}
		}
	}

	if (useSizeLimit)
	{
		// check if size limit exceeded
		TQString trashPathName = trashPath + "/files/";
		DiscSpaceUtil util(trashPathName);
		unsigned long currTrashSize = util.sizeOfPath(trashPathName);
		unsigned long trashLimit = 0;
		if (sizeLimitType == TrashConstant::SIZE_LIMIT_PERCENT)
		{
			trashLimit = (unsigned long)(1024 * percent * util.size() / 100.0);
		}
		else if (sizeLimitType == TrashConstant::SIZE_LIMIT_FIXED)
		{
			double trashLimitTemp = fixedSize;
			while (fixedSizeUnit > TrashConstant::SIZE_ID_B)
			{
				trashLimitTemp *= 1024;
				--fixedSizeUnit;
			}
			trashLimit = (unsigned long)trashLimitTemp;
		}
		if (currTrashSize > trashLimit)
		{
			if (actionType == TrashConstant::ACTION_WARNING)
			{
				// warn the user only
        KMessageBox::error(nullptr, i18n("The current size of trash folder '%1' is bigger than the allowed size.\n"
																	 "Clean the trash manually.").arg(util.mountPoint()));
				return;
			}
			else
			{
				TQDir dir(trashPath + "/files");
				const TQFileInfoList *infos = nullptr;
				if (actionType == TrashConstant::ACTION_DELETE_OLDEST)
				{
					// delete oldest files first
					infos = dir.entryInfoList(TQDir::Files | TQDir::Dirs, TQDir::Time | TQDir::Reversed);
				}
				else if (actionType == TrashConstant::ACTION_DELETE_BIGGEST)
				{
					// delete biggest files first
					infos = dir.entryInfoList(TQDir::Files | TQDir::Dirs, TQDir::Size);
				}
				else
				{
					tqWarning("<TrashImpl::resizeTrash> Should never happen!");
					return;
				}

				TQFileInfoListIterator it(*infos);
				TQFileInfo *info;
				bool deleteFurther = true;
				while ((info = it.current()) != nullptr && deleteFurther)
				{
					if (info->fileName() != "." && info->fileName() != "..")
					{
						del(trashId, info->fileName()); // delete trashed file
						if ((util.sizeOfPath(trashPathName)) < trashLimit)
						{
							// check whether we have enough space now
							deleteFurther = false;
						}
					}
					++it;
				}
			}
		}
	}
}

#include "trashimpl.moc"
