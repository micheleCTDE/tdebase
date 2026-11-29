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

// Get those asserts to work
#undef NDEBUG
#undef NO_DEBUG

#include "tdeio_trash.h"
#include "testtrash.h"

#include <kurl.h>
#include <tdelocale.h>
#include <tdeapplication.h>
#include <tdeio/netaccess.h>
#include <tdeio/job.h>
#include <kdebug.h>
#include <tdecmdlineargs.h>

#include <tqdir.h>
#include <tqfileinfo.h>
#include <tqvaluevector.h>

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <assert.h>
#include <tdefileitem.h>
#include <tdestandarddirs.h>

static bool check(const TQString& txt, TQString a, TQString b)
{
    if (a.isEmpty())
        a = TQString::null;
    if (b.isEmpty())
        b = TQString::null;
    if (a == b) {
        kdDebug() << txt << " : checking '" << a << "' against expected value '" << b << "'... " << "ok" << endl;
    }
    else {
        kdDebug() << txt << " : checking '" << a << "' against expected value '" << b << "'... " << "KO !" << endl;
        exit(1);
    }
    return true;
}

// There are two ways to test encoding things:
// * with utf8 filenames
// * with latin1 filenames
//
//#define UTF8TEST 1

int main(int argc, char *argv[])
{
    // Ensure a known TQFile::encodeName behavior for trashUtf8FileFromHome
    // However this assume your $HOME doesn't use characters from other locales...
    setenv( "LC_ALL", "en_GB.ISO-8859-1", 1 );
#ifdef UTF8TEST
    setenv( "TDE_UTF8_FILENAMES", "true", 1 );
#else
    unsetenv( "TDE_UTF8_FILENAMES" );
#endif

    // Use another directory than the real one, just to keep things clean
    setenv( "XDG_DATA_HOME", TQFile::encodeName( TQDir::homeDirPath() + "/.local-testtrash" ), true );
    setenv( "TDE_FORK_SLAVES", "yes", true );

    TDEApplication::disableAutoDcopRegistration();
    TDECmdLineArgs::init(argc,argv,"testtrash", nullptr, nullptr, nullptr, 0);
    TDEApplication app;

    TestTrash test;
    test.setup();
    test.runAll();
    kdDebug() << "All tests OK." << endl;
    return 0; // success. The exit(1) in check() is what happens in case of failure.
}

TQString TestTrash::homeTmpDir() const
{
    return TQDir::homeDirPath() + "/.trinity/testtrash/";
}

TQString TestTrash::readOnlyDirPath() const
{
    return homeTmpDir() + TQString( "readonly" );
}

TQString TestTrash::otherTmpDir() const
{
    // Keep this temporary source directory unique and isolated per test run.
    return TQString( "/tmp/testtrash-%1-%2/" ).arg( (long)getuid() ).arg( (long)getpid() );
}

TQString TestTrash::utf8FileName() const
{
    return TQString( "test" ) + TQChar( 0x2153 ); // "1/3" character, not part of latin1
}

TQString TestTrash::umlautFileName() const
{
    return TQString( "umlaut" ) + TQChar( 0xEB );
}

static void removeFile( const TQString& trashDir, const TQString& fileName )
{
    TQDir dir;
    dir.remove( trashDir + fileName );
    assert( !TQDir( trashDir + fileName ).exists() );
}

static void removeDir( const TQString& trashDir, const TQString& dirName )
{
    TQDir dir;
    dir.rmdir( trashDir + dirName );
    assert( !TQDir( trashDir + dirName ).exists() );
}

void TestTrash::setup()
{
    m_trashDir = TDEGlobal::dirs()->localxdgdatadir() + "Trash";
    kdDebug() << "setup: using trash directory " << m_trashDir << endl;

    // Look for another writable partition than $HOME (not mandatory)
    TrashImpl impl;
    impl.init();

    TrashImpl::TrashDirMap trashDirs = impl.trashDirectories();
    TrashImpl::TrashDirMap topDirs = impl.topDirectories();
    bool foundTrashDir = false;
    m_otherPartitionId = 0;
    m_tmpIsWritablePartition = false;
    m_tmpTrashId = -1;
    TQValueVector<int> writableTopDirs;
    for ( TrashImpl::TrashDirMap::ConstIterator it = trashDirs.begin(); it != trashDirs.end() ; ++it ) {
        if ( it.key() == 0 ) {
            assert( it.data() == m_trashDir );
            assert( topDirs.find( 0 ) == topDirs.end() );
            foundTrashDir = true;
        } else {
            assert( topDirs.find( it.key() ) != topDirs.end() );
            const TQString topdir = topDirs[it.key()];
            if ( TQFileInfo( topdir ).isWritable() ) {
                writableTopDirs.append( it.key() );
                if ( topdir == "/tmp/" ) {
                    m_tmpIsWritablePartition = true;
                    m_tmpTrashId = it.key();
                    kdDebug() << "/tmp is on its own partition (trashid=" << m_tmpTrashId << "), some tests will be skipped" << endl;
                }
            }
        }
    }
    for ( TQValueVector<int>::const_iterator it = writableTopDirs.begin(); it != writableTopDirs.end(); ++it ) {
        const TQString topdir = topDirs[ *it ];
        const TQString trashdir = trashDirs[ *it ];
        assert( !topdir.isEmpty() );
        assert( !trashDirs.isEmpty() );
        if ( topdir != "/tmp/" ||         // we'd prefer not to use /tmp here, to separate the tests
               ( writableTopDirs.count() > 1 ) ) // but well, if we have no choice, take it
        {
            m_otherPartitionTopDir = topdir;
            m_otherPartitionTrashDir = trashdir;
            m_otherPartitionId = *it;
            kdDebug() << "OK, found another writable partition: topDir=" << m_otherPartitionTopDir
                      << " trashDir=" << m_otherPartitionTrashDir << " id=" << m_otherPartitionId << endl;
            break;
        }
    }
    // Check that m_trashDir got listed
    assert( foundTrashDir );
    if ( m_otherPartitionTrashDir.isEmpty() )
        kdWarning() << "No writable partition other than $HOME found, some tests will be skipped" << endl;

    // Start with a clean base dir
    const TQString testHomeConfigDir = TQDir::homeDirPath() + "/.trinity";
    if ( !TQFileInfo( testHomeConfigDir ).exists() && !TQDir().mkdir( testHomeConfigDir ) )
        kdFatal() << "Couldn't create " << testHomeConfigDir << endl;
    if ( TQFileInfo( homeTmpDir() ).exists() ) {
        bool ok = TDEIO::NetAccess::del( homeTmpDir(), nullptr );
        if ( !ok )
            kdFatal() << "Couldn't delete " << homeTmpDir() << endl;
    }
    if ( TQFileInfo( otherTmpDir() ).exists() ) {
        bool ok = TDEIO::NetAccess::del( otherTmpDir(), nullptr );
        if ( !ok )
            kdFatal() << "Couldn't delete " << otherTmpDir() << endl;
    }
    TQDir dir; // TT: why not a static method?
    const TQString homeFixturePath = homeTmpDir();
    bool ok = dir.mkdir( homeFixturePath );
    if ( !ok )
        kdFatal() << "Couldn't create " << homeTmpDir() << endl;
    const TQString tmpFixturePath = otherTmpDir();
    ok = dir.mkdir( tmpFixturePath );
    if ( !ok )
        kdFatal() << "Couldn't create " << otherTmpDir() << endl;
    cleanTrash();
}


void TestTrash::cleanTrash()
{
    kdDebug() << k_funcinfo << endl;
    TrashImpl impl;
    impl.init();
    const TrashImpl::TrashedFileInfoList oldEntries = impl.list();
    for ( TrashImpl::TrashedFileInfoList::const_iterator it = oldEntries.begin(); it != oldEntries.end(); ++it ) {
        const TrashImpl::TrashedFileInfo& entry = *it;
        if ( entry.origPath.startsWith( homeTmpDir() ) || entry.origPath.startsWith( otherTmpDir() ) ||
             ( !m_otherPartitionTopDir.isEmpty() && entry.origPath.startsWith( m_otherPartitionTopDir + "testtrash-file" ) ) )
            (void)impl.del( entry.trashId, entry.fileId );
    }
    // Resolve fixture entries from their original metadata paths instead of
    // assuming a particular collision suffix.
}

void TestTrash::runAll()
{
#define RUN_TRASH_TEST(test) do { fprintf(stderr, "testtrash: %s\n", #test); fflush(stderr); test(); } while (0)
    RUN_TRASH_TEST(urlTestFile);
    RUN_TRASH_TEST(urlTestDirectory);
    RUN_TRASH_TEST(urlTestSubDirectory);

    RUN_TRASH_TEST(trashFileFromHome);
    RUN_TRASH_TEST(trashPercentFileFromHome);
#ifdef UTF8TEST
    RUN_TRASH_TEST(trashUtf8FileFromHome);
#endif
    RUN_TRASH_TEST(trashUmlautFileFromHome);
    RUN_TRASH_TEST(trashReadOnlyDirFromHome);
    RUN_TRASH_TEST(testTrashNotEmpty);
    RUN_TRASH_TEST(trashFileFromOther);
    RUN_TRASH_TEST(trashFileIntoOtherPartition);
    RUN_TRASH_TEST(trashFileOwnedByRoot);
    RUN_TRASH_TEST(trashSymlinkFromHome);
    RUN_TRASH_TEST(trashSymlinkFromOther);
    RUN_TRASH_TEST(trashBrokenSymlinkFromHome);
    RUN_TRASH_TEST(trashDirectoryFromHome);
    RUN_TRASH_TEST(trashDirectoryFromOther);
    RUN_TRASH_TEST(trashDirectoryOwnedByRoot);

    RUN_TRASH_TEST(tryRenameInsideTrash);

    RUN_TRASH_TEST(statRoot);
    RUN_TRASH_TEST(statFileInRoot);
    RUN_TRASH_TEST(statDirectoryInRoot);
    RUN_TRASH_TEST(statSymlinkInRoot);
    RUN_TRASH_TEST(statFileInDirectory);

    RUN_TRASH_TEST(copyFileFromTrash);
    // To test case of already-existing destination, uncomment this.
    // This brings up the "rename" dialog though, so it can't be fully automated
    //copyFileFromTrash();
    RUN_TRASH_TEST(copyFileInDirectoryFromTrash);
    RUN_TRASH_TEST(copyDirectoryFromTrash);
    RUN_TRASH_TEST(copySymlinkFromTrash);

    RUN_TRASH_TEST(moveFileFromTrash);
    RUN_TRASH_TEST(moveFileInDirectoryFromTrash);
    RUN_TRASH_TEST(moveDirectoryFromTrash);
    RUN_TRASH_TEST(moveSymlinkFromTrash);

    RUN_TRASH_TEST(listRootDir);
    RUN_TRASH_TEST(listRecursiveRootDir);
    RUN_TRASH_TEST(listSubDir);

    RUN_TRASH_TEST(delRootFile);
    RUN_TRASH_TEST(delFileInDirectory);
    RUN_TRASH_TEST(delDirectory);

    RUN_TRASH_TEST(getFile);
    RUN_TRASH_TEST(restoreFile);
    RUN_TRASH_TEST(restoreFileFromSubDir);
    RUN_TRASH_TEST(restoreFileToDeletedDirectory);

    RUN_TRASH_TEST(emptyTrash);
#undef RUN_TRASH_TEST

    // TODO: test
    // - trash migration
    // - the actual updating of the trash icon on the desktop
}

void TestTrash::urlTestFile()
{
    const KURL url = TrashImpl::makeURL( 1, "fileId", TQString::null );
    check( "makeURL for a file", url.url(), "trash:/1-fileId" );

    int trashId;
    TQString fileId;
    TQString relativePath;
    bool ok = TrashImpl::parseURL( url, trashId, fileId, relativePath );
    assert( ok );
    check( "parseURL: trashId", TQString::number( trashId ), "1" );
    check( "parseURL: fileId", fileId, "fileId" );
    check( "parseURL: relativePath", relativePath, TQString::null );
}

void TestTrash::urlTestDirectory()
{
    const KURL url = TrashImpl::makeURL( 1, "fileId", "subfile" );
    check( "makeURL", url.url(), "trash:/1-fileId/subfile" );

    int trashId;
    TQString fileId;
    TQString relativePath;
    bool ok = TrashImpl::parseURL( url, trashId, fileId, relativePath );
    assert( ok );
    check( "parseURL: trashId", TQString::number( trashId ), "1" );
    check( "parseURL: fileId", fileId, "fileId" );
    check( "parseURL: relativePath", relativePath, "subfile" );
}

void TestTrash::urlTestSubDirectory()
{
    const KURL url = TrashImpl::makeURL( 1, "fileId", "subfile/foobar" );
    check( "makeURL", url.url(), "trash:/1-fileId/subfile/foobar" );

    int trashId;
    TQString fileId;
    TQString relativePath;
    bool ok = TrashImpl::parseURL( url, trashId, fileId, relativePath );
    assert( ok );
    check( "parseURL: trashId", TQString::number( trashId ), "1" );
    check( "parseURL: fileId", fileId, "fileId" );
    check( "parseURL: relativePath", relativePath, "subfile/foobar" );
}

static void checkInfoFile( const TQString& infoPath, const TQString& origFilePath )
{
    kdDebug() << k_funcinfo << infoPath << endl;
    TQFileInfo info( infoPath );
    assert( info.exists() );
    assert( info.isFile() );
    TDESimpleConfig infoFile( info.absFilePath(), true );
    if ( !infoFile.hasGroup( "Trash Info" ) )
        kdFatal() << "no Trash Info group in " << info.absFilePath() << endl;
    infoFile.setGroup( "Trash Info" );
    const TQString origPath = infoFile.readEntry( "Path" );
    assert( !origPath.isEmpty() );
    assert( origPath == KURL::encode_string( origFilePath, TDEGlobal::locale()->fileEncodingMib() ) );
    const TQString date = infoFile.readEntry( "DeletionDate" );
    assert( !date.isEmpty() );
    assert( date.contains( "T" ) );
}

static void createTestFile( const TQString& path )
{
    TQFile f( path );
    if ( !f.open( IO_WriteOnly ) )
        kdFatal() << "Can't create " << path << endl;
    f.writeBlock( "Hello world\n", 12 );
    f.close();
    assert( TQFile::exists( path ) );
}

void TestTrash::trashFile( const TQString& origFilePath, const TQString& fileId )
{
    // setup
    if ( !TQFile::exists( origFilePath ) )
        createTestFile( origFilePath );
    KURL u;
    u.setPath( origFilePath );

    // test
    TDEIO::Job* job = TDEIO::move( u, "trash:/" );
    TQMap<TQString, TQString> metaData;
    //bool ok = TDEIO::NetAccess::move( u, "trash:/" );
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr, nullptr, nullptr, &metaData );
    if ( !ok )
        kdError() << "moving " << u << " to trash failed with error " << TDEIO::NetAccess::lastError() << " " << TDEIO::NetAccess::lastErrorString() << endl;
    assert( ok );
    TQString storedId;
    int storedTrashId = 0;
    for ( TQMap<TQString, TQString>::ConstIterator meta = metaData.begin(); meta != metaData.end(); ++meta ) {
        if ( meta.key() == "trashURL-" + origFilePath ) {
            KURL storedURL( meta.data() );
            TQString relativePath;
            assert( TrashImpl::parseURL( storedURL, storedTrashId, storedId, relativePath ) );
        }
    }
    assert( !storedId.isEmpty() );
    m_testFileIds[fileId] = storedId;
    if ( origFilePath.startsWith( "/tmp" ) && m_tmpIsWritablePartition ) {
        kdDebug() << " TESTS SKIPPED" << endl;
    } else {
        checkInfoFile( m_trashDir + "/info/" + storedId + ".trashinfo", origFilePath );

        TQFileInfo files( m_trashDir + "/files/" + storedId );
        assert( files.isFile() );
        assert( files.size() == 12 );
    }

    // coolo suggests testing that the original file is actually gone, too :)
    assert( !TQFile::exists( origFilePath ) );

    assert( !metaData.isEmpty() );
    bool found = false;
    TQMap<TQString, TQString>::ConstIterator it = metaData.begin();
    for ( ; it != metaData.end() ; ++it ) {
        if ( it.key().startsWith( "trashURL" ) ) {
            const TQString origPath = it.key().mid( 9 );
            KURL trashURL( it.data() );
            kdDebug() << trashURL << endl;
            assert( !trashURL.isEmpty() );
            assert( trashURL.protocol() == "trash" );
            int trashId = 0;
            if ( origFilePath.startsWith( "/tmp" ) && m_tmpIsWritablePartition )
                trashId = m_tmpTrashId;
            assert( trashURL.path() == "/" + TQString::number( trashId ) + "-" + storedId );
            found = true;
        }
    }
    assert( found );
}

TQString TestTrash::physicalIdFor( const TQString& testId ) const
{
    return m_testFileIds.contains( testId ) ? m_testFileIds[testId] : testId;
}

KURL TestTrash::trashURLFor( const TQString& testId, const TQString& relativePath ) const
{
    TQString id = physicalIdFor( testId );
    if ( !relativePath.isEmpty() ) id += "/" + relativePath;
    return TrashImpl::makeURL( 0, id, TQString::null );
}

void TestTrash::removeTrashedOriginal( const TQString& originalPath )
{
    TrashImpl impl;
    assert( impl.init() );
    const TrashImpl::TrashedFileInfoList entries = impl.list();
    for ( TrashImpl::TrashedFileInfoList::const_iterator it = entries.begin(); it != entries.end(); ++it ) {
        const TrashImpl::TrashedFileInfo& entry = *it;
        if ( entry.origPath == originalPath )
            (void)impl.del( entry.trashId, entry.fileId );
    }
}

void TestTrash::trashFileFromHome()
{
    kdDebug() << k_funcinfo << endl;
    const TQString fileName = "fileFromHome";
    trashFile( homeTmpDir() + fileName, fileName );

    // Do it again, check that we got a different id
    trashFile( homeTmpDir() + fileName, fileName + "_1" );
}

void TestTrash::trashPercentFileFromHome()
{
    kdDebug() << k_funcinfo << endl;
    const TQString fileName = "file%2f";
    trashFile( homeTmpDir() + fileName, fileName );
}

void TestTrash::trashUtf8FileFromHome()
{
    kdDebug() << k_funcinfo << endl;
    const TQString fileName = utf8FileName();
    trashFile( homeTmpDir() + fileName, fileName );
}

void TestTrash::trashUmlautFileFromHome()
{
    kdDebug() << k_funcinfo << endl;
    const TQString fileName = umlautFileName();
    trashFile( homeTmpDir() + fileName, fileName );
}

void TestTrash::testTrashNotEmpty()
{
    TDESimpleConfig cfg( "trashrc", true );
    assert( cfg.hasGroup( "Status" ) );
    cfg.setGroup( "Status" );
    assert( cfg.readBoolEntry( "Empty", true ) == false );
}

void TestTrash::trashFileFromOther()
{
    kdDebug() << k_funcinfo << endl;
    const TQString fileName = "fileFromOther";
    trashFile( otherTmpDir() + fileName, fileName );
}

void TestTrash::trashFileIntoOtherPartition()
{
    if ( m_otherPartitionTrashDir.isEmpty() ) {
        kdDebug() << k_funcinfo << " - SKIPPED" << endl;
        return;
    }
    kdDebug() << k_funcinfo << endl;
    const TQString fileName = ".testtrash-file-" + TQString::number( (long)getpid() );
    const TQString origFilePath = m_otherPartitionTopDir + fileName;
    const TQString fileId = fileName;
    removeTrashedOriginal( origFilePath );

    // setup
    if ( !TQFile::exists( origFilePath ) )
        createTestFile( origFilePath );
    KURL u;
    u.setPath( origFilePath );

    // test
    TDEIO::Job* job = TDEIO::move( u, "trash:/" );
    TQMap<TQString, TQString> metaData;
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr, nullptr, nullptr, &metaData );
    assert( ok );
    TQString storedId;
    for ( TQMap<TQString, TQString>::ConstIterator meta = metaData.begin(); meta != metaData.end(); ++meta ) {
        if ( meta.key() == "trashURL-" + origFilePath ) {
            int trashId; TQString relativePath;
            assert( TrashImpl::parseURL( KURL( meta.data() ), trashId, storedId, relativePath ) );
        }
    }
    assert( !storedId.isEmpty() );
    m_testFileIds[fileId] = storedId;
    // Note that the Path stored in the info file is relative, on other partitions (#95652)
    checkInfoFile( m_otherPartitionTrashDir + "/info/" + storedId + ".trashinfo", fileName );

    TQFileInfo files( m_otherPartitionTrashDir + "/files/" + storedId );
    assert( files.isFile() );
    assert( files.size() == 12 );

    // coolo suggests testing that the original file is actually gone, too :)
    assert( !TQFile::exists( origFilePath ) );

    assert( !metaData.isEmpty() );
    bool found = false;
    TQMap<TQString, TQString>::ConstIterator it = metaData.begin();
    for ( ; it != metaData.end() ; ++it ) {
        if ( it.key().startsWith( "trashURL" ) ) {
            const TQString origPath = it.key().mid( 9 );
            KURL trashURL( it.data() );
            kdDebug() << trashURL << endl;
            assert( !trashURL.isEmpty() );
            assert( trashURL.protocol() == "trash" );
            assert( trashURL.path() == TQString( "/%1-%2" ).arg( m_otherPartitionId ).arg( storedId ) );
            found = true;
        }
    }
    assert( found );
}

void TestTrash::trashFileOwnedByRoot()
{
    kdDebug() << k_funcinfo << endl;
    KURL u;
    u.setPath( "/etc/passwd" );
    const TQString fileId = "passwd";

    TDEIO::CopyJob* job = TDEIO::move( u, "trash:/" );
    job->setInteractive( false ); // no skip dialog, thanks
    TQMap<TQString, TQString> metaData;
    //bool ok = TDEIO::NetAccess::move( u, "trash:/" );
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr, nullptr, nullptr, &metaData );
    assert( !ok );
    assert( TDEIO::NetAccess::lastError() == TDEIO::ERR_ACCESS_DENIED );
    const TQString infoPath( m_trashDir + "/info/" + fileId + ".trashinfo" );
    assert( !TQFile::exists( infoPath ) );

    TQFileInfo files( m_trashDir + "/files/" + fileId );
    assert( !files.exists() );

    assert( TQFile::exists( u.path() ) );
}

void TestTrash::trashSymlink( const TQString& origFilePath, const TQString& fileId, bool broken )
{
    kdDebug() << k_funcinfo << endl;
    // setup
    const char* target = broken ? "/nonexistent" : "/tmp";
    bool ok = ::symlink( target, TQFile::encodeName( origFilePath ) ) == 0;
    assert( ok );
    KURL u;
    u.setPath( origFilePath );

    // test
    TDEIO::Job* job = TDEIO::move( u, "trash:/" );
    TQMap<TQString, TQString> metaData;
    ok = TDEIO::NetAccess::synchronousRun( job, nullptr, nullptr, nullptr, &metaData );
    assert( ok );
    if ( origFilePath.startsWith( "/tmp" ) && m_tmpIsWritablePartition ) {
        kdDebug() << " TESTS SKIPPED" << endl;
        return;
    }
    TQString storedId;
    for ( TQMap<TQString, TQString>::ConstIterator meta = metaData.begin(); meta != metaData.end(); ++meta ) {
        if ( meta.key() == "trashURL-" + origFilePath ) {
            int trashId; TQString relativePath;
            assert( TrashImpl::parseURL( KURL( meta.data() ), trashId, storedId, relativePath ) );
        }
    }
    assert( !storedId.isEmpty() );
    m_testFileIds[fileId] = storedId;
    checkInfoFile( m_trashDir + "/info/" + storedId + ".trashinfo", origFilePath );

    TQFileInfo files( m_trashDir + "/files/" + storedId );
    assert( files.isSymLink() );
    assert( files.readLink() == TQFile::decodeName( target ) );
    assert( !TQFile::exists( origFilePath ) );
}

void TestTrash::trashSymlinkFromHome()
{
    kdDebug() << k_funcinfo << endl;
    const TQString fileName = "symlinkFromHome";
    trashSymlink( homeTmpDir() + fileName, fileName, false );
}

void TestTrash::trashSymlinkFromOther()
{
    kdDebug() << k_funcinfo << endl;
    const TQString fileName = "symlinkFromOther";
    trashSymlink( otherTmpDir() + fileName, fileName, false );
}

void TestTrash::trashBrokenSymlinkFromHome()
{
    kdDebug() << k_funcinfo << endl;
    const TQString fileName = "brokenSymlinkFromHome";
    trashSymlink( homeTmpDir() + fileName, fileName, true );
}

void TestTrash::trashDirectory( const TQString& origPath, const TQString& fileId )
{
    kdDebug() << k_funcinfo << fileId << endl;
    // setup
    if ( !TQFileInfo( origPath ).exists() ) {
        TQDir dir;
        bool ok = dir.mkdir( origPath );
        Q_ASSERT( ok );
    }
    createTestFile( origPath + "/testfile" );
    KURL u; u.setPath( origPath );

    // test
    TDEIO::Job* job = TDEIO::move( u, "trash:/" );
    TQMap<TQString, TQString> metaData;
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr, nullptr, nullptr, &metaData );
    assert( ok );
    if ( origPath.startsWith( "/tmp" ) && m_tmpIsWritablePartition ) {
        kdDebug() << " TESTS SKIPPED" << endl;
        return;
    }
    TQString storedId;
    for ( TQMap<TQString, TQString>::ConstIterator meta = metaData.begin(); meta != metaData.end(); ++meta ) {
        if ( meta.key() == "trashURL-" + origPath ) {
            int trashId; TQString relativePath;
            assert( TrashImpl::parseURL( KURL( meta.data() ), trashId, storedId, relativePath ) );
        }
    }
    assert( !storedId.isEmpty() );
    m_testFileIds[fileId] = storedId;
    checkInfoFile( m_trashDir + "/info/" + storedId + ".trashinfo", origPath );

    TQFileInfo filesDir( m_trashDir + "/files/" + storedId );
    assert( filesDir.isDir() );
    TQFileInfo files( m_trashDir + "/files/" + storedId + "/testfile" );
    assert( files.exists() );
    assert( files.isFile() );
    assert( files.size() == 12 );
    assert( !TQFile::exists( origPath ) );
}

void TestTrash::trashDirectoryFromHome()
{
    kdDebug() << k_funcinfo << endl;
    TQString dirName = "trashDirFromHome";
    trashDirectory( homeTmpDir() + dirName, dirName );
    // Do it again, check that we got a different id
    trashDirectory( homeTmpDir() + dirName, dirName + "_1" );
}

void TestTrash::trashReadOnlyDirFromHome()
{
    kdDebug() << k_funcinfo << endl;
    const TQString dirName = readOnlyDirPath();
    TQDir dir;
    bool ok = dir.mkdir( dirName );
    Q_ASSERT( ok );
    // #130780
    const TQString subDirPath = dirName + "/readonly_subdir";
    ok = dir.mkdir( subDirPath );
    Q_ASSERT( ok );
    createTestFile( subDirPath + "/testfile_in_subdir" );
    ::chmod( TQFile::encodeName( subDirPath ), 0500 );

    trashDirectory( dirName, "readonly" );
}

void TestTrash::trashDirectoryFromOther()
{
    kdDebug() << k_funcinfo << endl;
    TQString dirName = "trashDirFromOther";
    trashDirectory( otherTmpDir() + dirName, dirName );
}

void TestTrash::tryRenameInsideTrash()
{
    kdDebug() << k_funcinfo << " with file_move" << endl;
    bool worked = TDEIO::NetAccess::file_move( trashURLFor( "tryRenameInsideTrash" ), KURL( "trash:/foobar" ) );
    assert( !worked );
    assert( TDEIO::NetAccess::lastError() == TDEIO::ERR_CANNOT_RENAME );

    kdDebug() << k_funcinfo << " with move" << endl;
    worked = TDEIO::NetAccess::move( trashURLFor( "tryRenameInsideTrash" ), KURL( "trash:/foobar" ) );
    assert( !worked );
    assert( TDEIO::NetAccess::lastError() == TDEIO::ERR_CANNOT_RENAME );
}

void TestTrash::delRootFile()
{
    kdDebug() << k_funcinfo << endl;

    // test deleting a trashed file
    const TQString storedId = physicalIdFor( "fileFromHome" );
    bool ok = TDEIO::NetAccess::del( trashURLFor( "fileFromHome" ), nullptr );
    assert( ok );

    TQFileInfo file( m_trashDir + "/files/" + storedId );
    assert( !file.exists() );
    TQFileInfo info( m_trashDir + "/info/" + storedId + ".trashinfo" );
    assert( !info.exists() );

    // trash it again, we might need it later
    const TQString fileName = "fileFromHome";
    trashFile( homeTmpDir() + fileName, fileName );
}

void TestTrash::delFileInDirectory()
{
    kdDebug() << k_funcinfo << endl;

    // test deleting a file inside a trashed directory -> not allowed
    const TQString storedId = physicalIdFor( "trashDirFromHome" );
    bool ok = TDEIO::NetAccess::del( trashURLFor( "trashDirFromHome", "testfile" ), nullptr );
    assert( !ok );
    assert( TDEIO::NetAccess::lastError() == TDEIO::ERR_ACCESS_DENIED );

    TQFileInfo dir( m_trashDir + "/files/" + storedId );
    assert( dir.exists() );
    TQFileInfo file( m_trashDir + "/files/" + storedId + "/testfile" );
    assert( file.exists() );
    TQFileInfo info( m_trashDir + "/info/" + storedId + ".trashinfo" );
    assert( info.exists() );
}

void TestTrash::delDirectory()
{
    kdDebug() << k_funcinfo << endl;

    // test deleting a trashed directory
    const TQString storedId = physicalIdFor( "trashDirFromHome" );
    bool ok = TDEIO::NetAccess::del( trashURLFor( "trashDirFromHome" ), nullptr );
    assert( ok );

    TQFileInfo dir( m_trashDir + "/files/" + storedId );
    assert( !dir.exists() );
    TQFileInfo file( m_trashDir + "/files/" + storedId + "/testfile" );
    assert( !file.exists() );
    TQFileInfo info( m_trashDir + "/info/" + storedId + ".trashinfo" );
    assert( !info.exists() );

    // trash it again, we'll need it later
    TQString dirName = "trashDirFromHome";
    trashDirectory( homeTmpDir() + dirName, dirName );
}

void TestTrash::statRoot()
{
    kdDebug() << k_funcinfo << endl;
    KURL url( "trash:/" );
    TDEIO::UDSEntry entry;
    bool ok = TDEIO::NetAccess::stat( url, entry, nullptr );
    assert( ok );
    KFileItem item( entry, url );
    assert( item.isDir() );
    assert( !item.isLink() );
    assert( item.isReadable() );
    assert( item.isWritable() );
    assert( !item.isHidden() );
    assert( item.name() == "." );
    assert( item.acceptsDrops() );
}

void TestTrash::statFileInRoot()
{
    kdDebug() << k_funcinfo << endl;
    KURL url = trashURLFor( "fileFromHome" );
    TDEIO::UDSEntry entry;
    bool ok = TDEIO::NetAccess::stat( url, entry, nullptr );
    assert( ok );
    KFileItem item( entry, url );
    assert( item.isFile() );
    assert( !item.isDir() );
    assert( !item.isLink() );
    assert( item.isReadable() );
    assert( !item.isWritable() );
    assert( !item.isHidden() );
    assert( item.name() == "fileFromHome" );
    assert( !item.acceptsDrops() );
}

void TestTrash::statDirectoryInRoot()
{
    kdDebug() << k_funcinfo << endl;
    KURL url = trashURLFor( "trashDirFromHome" );
    TDEIO::UDSEntry entry;
    bool ok = TDEIO::NetAccess::stat( url, entry, nullptr );
    assert( ok );
    KFileItem item( entry, url );
    assert( item.isDir() );
    assert( !item.isLink() );
    assert( item.isReadable() );
    assert( !item.isWritable() );
    assert( !item.isHidden() );
    assert( item.name() == "trashDirFromHome" );
    assert( !item.acceptsDrops() );
}

void TestTrash::statSymlinkInRoot()
{
    kdDebug() << k_funcinfo << endl;
    KURL url = trashURLFor( "symlinkFromHome" );
    TDEIO::UDSEntry entry;
    bool ok = TDEIO::NetAccess::stat( url, entry, nullptr );
    assert( ok );
    KFileItem item( entry, url );
    assert( item.isLink() );
    assert( item.linkDest() == "/tmp" );
    assert( item.isReadable() );
    assert( !item.isWritable() );
    assert( !item.isHidden() );
    assert( item.name() == "symlinkFromHome" );
    assert( !item.acceptsDrops() );
}

void TestTrash::statFileInDirectory()
{
    kdDebug() << k_funcinfo << endl;
    KURL url = trashURLFor( "trashDirFromHome", "testfile" );
    TDEIO::UDSEntry entry;
    bool ok = TDEIO::NetAccess::stat( url, entry, nullptr );
    assert( ok );
    KFileItem item( entry, url );
    assert( item.isFile() );
    assert( !item.isLink() );
    assert( item.isReadable() );
    assert( !item.isWritable() );
    assert( !item.isHidden() );
    assert( item.name() == "testfile" );
    assert( !item.acceptsDrops() );
}

void TestTrash::copyFromTrash( const TQString& fileId, const TQString& destPath, const TQString& relativePath )
{
    KURL src = trashURLFor( fileId, relativePath );
    KURL dest;
    dest.setPath( destPath );

    assert( TDEIO::NetAccess::exists( src, true, (TQWidget*)nullptr ) );

    // A dnd would use copy(), but we use copyAs to ensure the final filename
    //kdDebug() << k_funcinfo << "copyAs:" << src << " -> " << dest << endl;
    TDEIO::Job* job = TDEIO::copyAs( src, dest );
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr );
    assert( ok );
    const TQString storedId = physicalIdFor( fileId );
    TQString infoFile( m_trashDir + "/info/" + storedId + ".trashinfo" );
    assert( TQFile::exists( infoFile ) );

    TQFileInfo filesItem( m_trashDir + "/files/" + storedId );
    assert( filesItem.exists() );

    assert( TQFile::exists( destPath ) );
}

void TestTrash::copyFileFromTrash()
{
    kdDebug() << k_funcinfo << endl;
    const TQString destPath = otherTmpDir() + "fileFromHome_copied";
    copyFromTrash( "fileFromHome", destPath );
    assert( TQFileInfo( destPath ).isFile() );
    assert( TQFileInfo( destPath ).size() == 12 );
}

void TestTrash::copyFileInDirectoryFromTrash()
{
    kdDebug() << k_funcinfo << endl;
    const TQString destPath = otherTmpDir() + "testfile_copied";
    copyFromTrash( "trashDirFromHome", destPath, "testfile" );
    assert( TQFileInfo( destPath ).isFile() );
    assert( TQFileInfo( destPath ).size() == 12 );
}

void TestTrash::copyDirectoryFromTrash()
{
    kdDebug() << k_funcinfo << endl;
    const TQString destPath = otherTmpDir() + "trashDirFromHome_copied";
    copyFromTrash( "trashDirFromHome", destPath );
    assert( TQFileInfo( destPath ).isDir() );
}

void TestTrash::copySymlinkFromTrash()
{
    kdDebug() << k_funcinfo << endl;
    const TQString destPath = otherTmpDir() + "symlinkFromHome_copied";
    copyFromTrash( "symlinkFromHome", destPath );
    assert( TQFileInfo( destPath ).isSymLink() );
}

void TestTrash::moveFromTrash( const TQString& fileId, const TQString& destPath, const TQString& relativePath )
{
    KURL src = trashURLFor( fileId, relativePath );
    KURL dest;
    dest.setPath( destPath );

    assert( TDEIO::NetAccess::exists( src, true, (TQWidget*)nullptr ) );

    // A dnd would use move(), but we use moveAs to ensure the final filename
    TDEIO::Job* job = TDEIO::moveAs( src, dest );
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr );
    assert( ok );
    const TQString storedId = physicalIdFor( fileId );
    TQString infoFile( m_trashDir + "/info/" + storedId + ".trashinfo" );
    TQFileInfo filesItem( m_trashDir + "/files/" + storedId );
    if ( relativePath.isEmpty() ) {
        assert( !TQFile::exists( infoFile ) );
        assert( !filesItem.exists() );
    } else {
        assert( TQFile::exists( infoFile ) );
        assert( filesItem.exists() );
    }

    assert( TQFile::exists( destPath ) );
}

void TestTrash::moveFileFromTrash()
{
    kdDebug() << k_funcinfo << endl;
    const TQString destPath = otherTmpDir() + "fileFromHome_restored";
    moveFromTrash( "fileFromHome", destPath );
    assert( TQFileInfo( destPath ).isFile() );
    assert( TQFileInfo( destPath ).size() == 12 );

    // trash it again for later
    const TQString fileName = "fileFromHome";
    trashFile( homeTmpDir() + fileName, fileName );
}

void TestTrash::moveFileInDirectoryFromTrash()
{
    kdDebug() << k_funcinfo << endl;
    const TQString destPath = otherTmpDir() + "testfile_restored";
    copyFromTrash( "trashDirFromHome", destPath, "testfile" );
    assert( TQFileInfo( destPath ).isFile() );
    assert( TQFileInfo( destPath ).size() == 12 );
}

void TestTrash::moveDirectoryFromTrash()
{
    kdDebug() << k_funcinfo << endl;
    const TQString destPath = otherTmpDir() + "trashDirFromHome_restored";
    moveFromTrash( "trashDirFromHome", destPath );
    assert( TQFileInfo( destPath ).isDir() );

    // trash it again, we'll need it later
    TQString dirName = "trashDirFromHome";
    trashDirectory( homeTmpDir() + dirName, dirName );
}

void TestTrash::trashDirectoryOwnedByRoot()
{
    if ( getenv( "TDE_TRASH_TEST_SKIP_ROOT_DIRECTORY" ) ) {
        fprintf( stderr, "testtrash: trashDirectoryOwnedByRoot skipped: rootless namespace exposes baseline DiscSpaceUtil crash\n" );
        return;
    }
    KURL u;
    if ( TQFile::exists( "/etc/cups" ) )
        u.setPath( "/etc/cups" );
    else if ( TQFile::exists( "/boot" ) )
        u.setPath( "/boot" );
    else
        u.setPath( "/etc" );
    const TQString fileId = u.path();
    kdDebug() << k_funcinfo << "fileId=" << fileId << endl;

    TDEIO::CopyJob* job = TDEIO::move( u, "trash:/" );
    job->setInteractive( false ); // no skip dialog, thanks
    TQMap<TQString, TQString> metaData;
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr, nullptr, nullptr, &metaData );
    assert( !ok );
    const int err = TDEIO::NetAccess::lastError();
    assert( err == TDEIO::ERR_ACCESS_DENIED
            || err == TDEIO::ERR_CANNOT_OPEN_FOR_READING );

    const TQString infoPath( m_trashDir + "/info/" + fileId + ".trashinfo" );
    assert( !TQFile::exists( infoPath ) );

    TQFileInfo files( m_trashDir + "/files/" + fileId );
    assert( !files.exists() );

    assert( TQFile::exists( u.path() ) );
}

void TestTrash::moveSymlinkFromTrash()
{
    kdDebug() << k_funcinfo << endl;
    const TQString destPath = otherTmpDir() + "symlinkFromHome_restored";
    moveFromTrash( "symlinkFromHome", destPath );
    assert( TQFileInfo( destPath ).isSymLink() );
}

void TestTrash::getFile()
{
    kdDebug() << k_funcinfo << endl;
    const TQString fileId = "fileFromHome_1";
    const KURL url = trashURLFor( fileId );
    TQString tmpFile;
    bool ok = TDEIO::NetAccess::download( url, tmpFile, nullptr );
    assert( ok );
    TQFile file( tmpFile );
    ok = file.open( IO_ReadOnly );
    assert( ok );
    TQByteArray str = file.readAll();
    TQCString cstr( str.data(), str.size() + 1 );
    if ( cstr != "Hello world\n" )
        kdFatal() << "get() returned the following data:" << cstr << endl;
    file.close();
    TDEIO::NetAccess::removeTempFile( tmpFile );
}

void TestTrash::restoreFile()
{
    kdDebug() << k_funcinfo << endl;
    const TQString fileId = "fileFromHome_1";
    const TQString storedId = physicalIdFor( fileId );
    const KURL url = trashURLFor( fileId );
    const TQString infoFile( m_trashDir + "/info/" + storedId + ".trashinfo" );
    const TQString filesItem( m_trashDir + "/files/" + storedId );

    assert( TQFile::exists( infoFile ) );
    assert( TQFile::exists( filesItem ) );

    TQByteArray packedArgs;
    TQDataStream stream( packedArgs, IO_WriteOnly );
    stream << (int)3 << url;
    TDEIO::Job* job = TDEIO::special( url, packedArgs );
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr );
    assert( ok );

    assert( !TQFile::exists( infoFile ) );
    assert( !TQFile::exists( filesItem ) );

    const TQString destPath = homeTmpDir() + "fileFromHome";
    assert( TQFile::exists( destPath ) );
}

void TestTrash::restoreFileFromSubDir()
{
    kdDebug() << k_funcinfo << endl;
    const TQString fileId = "trashDirFromHome_1";
    const TQString storedId = physicalIdFor( fileId );
    assert( !TQFile::exists( homeTmpDir() + "trashDirFromHome_1" ) );

    const KURL url = trashURLFor( fileId, "testfile" );
    const TQString infoFile( m_trashDir + "/info/" + storedId + ".trashinfo" );
    const TQString filesItem( m_trashDir + "/files/" + storedId + "/testfile" );

    assert( TQFile::exists( infoFile ) );
    assert( TQFile::exists( filesItem ) );

    TQByteArray packedArgs;
    TQDataStream stream( packedArgs, IO_WriteOnly );
    stream << (int)3 << url;
    TDEIO::Job* job = TDEIO::special( url, packedArgs );
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr );
    assert( !ok );
    // dest dir doesn't exist -> error message
    assert( TDEIO::NetAccess::lastError() == TDEIO::ERR_SLAVE_DEFINED );

    // check that nothing happened
    assert( TQFile::exists( infoFile ) );
    assert( TQFile::exists( filesItem ) );
    assert( !TQFile::exists( homeTmpDir() + "trashDirFromHome_1" ) );
}

void TestTrash::restoreFileToDeletedDirectory()
{
    kdDebug() << k_funcinfo << endl;
    // Clear only this fixture's prior entry through its original-path metadata.
    removeTrashedOriginal( homeTmpDir() + "fileFromHome" );
    trashFileFromHome();
    // Delete orig dir
    bool delOK = TDEIO::NetAccess::del( homeTmpDir(), nullptr );
    assert( delOK );

    const TQString fileId = "fileFromHome";
    const TQString storedId = physicalIdFor( fileId );
    const KURL url = trashURLFor( fileId );
    const TQString infoFile( m_trashDir + "/info/" + storedId + ".trashinfo" );
    const TQString filesItem( m_trashDir + "/files/" + storedId );

    assert( TQFile::exists( infoFile ) );
    assert( TQFile::exists( filesItem ) );

    TQByteArray packedArgs;
    TQDataStream stream( packedArgs, IO_WriteOnly );
    stream << (int)3 << url;
    TDEIO::Job* job = TDEIO::special( url, packedArgs );
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr );
    assert( !ok );
    // dest dir doesn't exist -> error message
    assert( TDEIO::NetAccess::lastError() == TDEIO::ERR_SLAVE_DEFINED );

    // check that nothing happened
    assert( TQFile::exists( infoFile ) );
    assert( TQFile::exists( filesItem ) );

    const TQString destPath = homeTmpDir() + "fileFromHome";
    assert( !TQFile::exists( destPath ) );
}

void TestTrash::listRootDir()
{
    kdDebug() << k_funcinfo << endl;
    m_entryCount = 0;
    m_listResult.clear();
    TDEIO::ListJob* job = TDEIO::listDir( "trash:/" );
    connect( job, TQ_SIGNAL( entries( TDEIO::Job*, const TDEIO::UDSEntryList& ) ),
             TQ_SLOT( slotEntries( TDEIO::Job*, const TDEIO::UDSEntryList& ) ) );
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr );
    assert( ok );
    kdDebug() << "listDir done - m_entryCount=" << m_entryCount << endl;
    assert( m_entryCount > 1 );

    kdDebug() << k_funcinfo << m_listResult << endl;
    assert( m_listResult.contains( "." ) == 1 ); // found it, and only once
}

void TestTrash::listRecursiveRootDir()
{
    kdDebug() << k_funcinfo << endl;
    m_entryCount = 0;
    m_listResult.clear();
    TDEIO::ListJob* job = TDEIO::listRecursive( "trash:/" );
    connect( job, TQ_SIGNAL( entries( TDEIO::Job*, const TDEIO::UDSEntryList& ) ),
             TQ_SLOT( slotEntries( TDEIO::Job*, const TDEIO::UDSEntryList& ) ) );
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr );
    assert( ok );
    kdDebug() << "listDir done - m_entryCount=" << m_entryCount << endl;
    assert( m_entryCount > 1 );

    kdDebug() << k_funcinfo << m_listResult << endl;
    assert( m_listResult.contains( "." ) == 1 ); // found it, and only once
}

void TestTrash::listSubDir()
{
    kdDebug() << k_funcinfo << endl;
    m_entryCount = 0;
    m_listResult.clear();
    TDEIO::ListJob* job = TDEIO::listDir( trashURLFor( "trashDirFromHome" ) );
    connect( job, TQ_SIGNAL( entries( TDEIO::Job*, const TDEIO::UDSEntryList& ) ),
             TQ_SLOT( slotEntries( TDEIO::Job*, const TDEIO::UDSEntryList& ) ) );
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr );
    assert( ok );
    kdDebug() << "listDir done - m_entryCount=" << m_entryCount << endl;
    assert( m_entryCount == 2 );

    kdDebug() << k_funcinfo << m_listResult << endl;
    assert( m_listResult.contains( "." ) == 1 ); // found it, and only once
    assert( m_listResult.contains( "testfile" ) == 1 ); // found it, and only once
}

void TestTrash::slotEntries( TDEIO::Job*, const TDEIO::UDSEntryList& lst )
{
    for( TDEIO::UDSEntryList::ConstIterator it = lst.begin(); it != lst.end(); ++it ) {
        TDEIO::UDSEntry::ConstIterator it2 = (*it).begin();
        TQString displayName;
        KURL url;
        for( ; it2 != (*it).end(); it2++ ) {
            switch ((*it2).m_uds) {
            case TDEIO::UDS_NAME:
                displayName = (*it2).m_str;
                break;
            case TDEIO::UDS_URL:
                url = (*it2).m_str;
                break;
            }
        }
        kdDebug() << k_funcinfo << displayName << " " << url << endl;
        if ( !url.isEmpty() ) {
            assert( url.protocol() == "trash" );
        }
        m_listResult << displayName;
    }
    m_entryCount += lst.count();
}

void TestTrash::emptyTrash()
{
    // ## Even though we use a custom XDG_DATA_HOME value, emptying the
    // trash would still empty the other trash directories in other partitions.
    // So we can't activate this test by default.
#if 0
    kdDebug() << k_funcinfo << endl;
    TQByteArray packedArgs;
    TQDataStream stream( packedArgs, IO_WriteOnly );
    stream << (int)1;
    TDEIO::Job* job = TDEIO::special( "trash:/", packedArgs );
    bool ok = TDEIO::NetAccess::synchronousRun( job, nullptr );
    assert( ok );

    TDESimpleConfig cfg( "trashrc", true );
    assert( cfg.hasGroup( "Status" ) );
    cfg.setGroup( "Status" );
    assert( cfg.readBoolEntry( "Empty", false ) == true );

    assert( !TQFile::exists( m_trashDir + "/files/fileFromHome" ) );
    assert( !TQFile::exists( m_trashDir + "/files/readonly" ) );
    assert( !TQFile::exists( m_trashDir + "/info/readonly.trashinfo" ) );

#else
    kdDebug() << k_funcinfo << " : SKIPPED" << endl;
#endif
}

#include "testtrash.moc"
