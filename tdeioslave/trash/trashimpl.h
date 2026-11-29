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

#ifndef TRASHIMPL_H
#define TRASHIMPL_H

#include <tdeio/jobclasses.h>
#include <tdesimpleconfig.h>

#include <tqstring.h>
#include <tqdatetime.h>
#include <tqtimer.h>
#include <assert.h>

namespace TDEIO { class SlaveBase; }

/**
 * Implementation of all low-level operations done by tdeio_trash
 * The structure of the trash directory follows the freedesktop.org standard <TODO URL>
 */
class TrashImpl : public TQObject
{
    TQ_OBJECT
public:
    class OperationLock {
    public:
        OperationLock( TrashImpl& impl, int trashId, const OperationLock* inheritedLock = 0 );
        ~OperationLock();
        bool isLocked() const { return m_fd >= 0 || m_fd == -2; }
        /// Legacy jobs retain their previous behavior if this platform/filesystem
        /// cannot flock directories. Conditional jobs must still require isLocked().
        bool canProceedLegacy() const { return isLocked() || m_lockUnavailable; }
        bool protectsTrash( int trashId ) const { return isLocked() && m_trashId == trashId; }
    private:
        int m_fd;
        int m_trashId;
        bool m_lockUnavailable;
    };

    TrashImpl();

    /// Check the "home" trash directory
    /// This MUST be called before doing anything else
    bool init();

    /// Return the trash directory selected for a local source path.
    int trashDirectoryIdForPath( const TQString& origPath );

    /// Create info for a file to be trashed
    /// Returns trashId and fileId
    /// The caller is then responsible for actually trashing the file
    bool createInfo( const TQString& origPath, int& trashId, TQString& fileId );

    /// Delete info file for a file to be trashed
    /// Usually used for undoing what createInfo did if trashing failed
    bool deleteInfo( int trashId, const TQString& fileId );

    /// Moving a file or directory into the trash. The ids come from createInfo.
    bool moveToTrash( const TQString& origPath, int trashId, const TQString& fileId );

    /// Moving a file or directory out of the trash. The ids come from createInfo.
    bool moveFromTrash( const TQString& origPath, int trashId, const TQString& fileId,
                        const TQString& relativePath, bool overwrite = false,
                        bool noReplace = true,
                        const TDEIO::SlaveBase* cancellationSource = 0 );

    /// Copying a file or directory into the trash. The ids come from createInfo.
    bool copyToTrash( const TQString& origPath, int trashId, const TQString& fileId );

    /// Copying a file or directory out of the trash. The ids come from createInfo.
    bool copyFromTrash( const TQString& origPath, int trashId, const TQString& fileId,
                        const TQString& relativePath, bool overwrite = false );

    /// Create a top-level trashed directory
    //bool mkdir( int trashId, const TQString& fileId, int permissions );

    /// Get rid of a trashed file
    bool del( int trashId, const TQString& fileId );

    /// Empty trash, i.e. delete all trashed files
    bool emptyTrash();

    /// Return true if the trash is empty
    bool isEmpty() const;

    struct TrashedFileInfo {
        enum IdentityStatus { IdentityUnavailable, IdentityAbsent, IdentityInvalid, IdentityValid };
        int trashId; // for the url
        TQString fileId; // for the url
        TQString physicalPath; // for stat'ing etc.
        TQString origPath; // from info file
        TQDateTime deletionDate; // from info file
        TQString stableIdentity; // independent generation token from X-TDE-Identity
        bool hasStableIdentity; // explicit marker written by this implementation
        IdentityStatus identityStatus; // validity state exposed through UDS_EXTRA
    };
    /// List trashed files
    typedef TQValueList<TrashedFileInfo> TrashedFileInfoList;
    TrashedFileInfoList list();
    /// List entries for a user interface, including records whose metadata
    /// cannot be verified. Internal deletion and size policies use list().
    TrashedFileInfoList listForDisplay();

    /// Return the info for a given trashed file
    bool infoForFile( int trashId, const TQString& fileId, TrashedFileInfo& info );

    /// Confirm under the caller's OperationLock that an identity occurs once
    /// in this metadata record and is bound to the URL's physical fileId.
    bool hasUniqueStableIdentity( int trashId, const TQString& fileId, const TQString& identity );

    /// Return the physicalPath for a given trashed file - helper method which
    /// encapsulates the call to infoForFile. Don't use if you need more info from TrashedFileInfo.
    TQString physicalPath( int trashId, const TQString& fileId, const TQString& relativePath );

    /// Move data from the old trash system to the new one
    void migrateOldTrash();

		/// Resize the trash based on the current settings if necessary
		void resizeTrash(int trashId);

    /// TDEIO error code
    int lastErrorCode() const { return m_lastErrorCode; }
    TQString lastErrorMessage() const { return m_lastErrorMessage; }

    TQStrList listDir( const TQString& physicalPath );

    static KURL makeURL( int trashId, const TQString& fileId, const TQString& relativePath );
    static bool parseURL( const KURL& url, int& trashId, TQString& fileId, TQString& relativePath );

    typedef TQMap<int, TQString> TrashDirMap;
    /// @internal This method is for TestTrash only. Home trash is included (id 0).
    TrashDirMap trashDirectories() const;
    /// @internal This method is for TestTrash only. No entry with id 0.
    TrashDirMap topDirectories() const;

private:
    /// Helper method. Moves a file or directory using the appropriate method.
    bool move( const TQString& src, const TQString& dest, bool noReplace = false,
               const TDEIO::SlaveBase* cancellationSource = 0 );
    bool copy( const TQString& src, const TQString& dest, bool overwrite = false );
    bool copy( const TQString& src, const TQString& dest, bool overwrite,
               const TDEIO::SlaveBase* cancellationSource );
    bool copyOrMoveViaStage( const TQString& src, const TQString& dest, bool moveSource,
                             const TDEIO::SlaveBase* cancellationSource = 0 );
    /// Helper method. Uses an atomic no-replace rename when requested.
    bool directRename( const TQString& src, const TQString& dest, bool noReplace, int& systemError );

    void fileAdded();
    void fileRemoved();

    bool adaptTrashSize( const TQString& origPath, int trashId );

    // Warning, returns error code, not a bool
    int testDir( const TQString& name ) const;
    void error( int e, const TQString& s );

    bool readInfoFile( const TQString& infoPath, TrashedFileInfo& info, int trashId );
    TrashedFileInfoList list( const TrashDirMap& trashDirectories,
                              bool includeUnavailableIdentity = false );

    TQString infoPath( int trashId, const TQString& fileId ) const;
    TQString filesPath( int trashId, const TQString& fileId ) const;

    /// Find the trash dir to use for a given file to delete, based on original path
    int findTrashDirectory( const TQString& origPath );

    TQString trashDirectoryPath( int trashId ) const;
    TQString topDirectoryPath( int trashId ) const;

    bool synchronousDel( const TQString& path, bool setLastErrorCode, bool isDir );

    void scanTrashDirectories() const;

    int idForTrashDirectory( const TQString& trashDir ) const;
    bool initTrashDirectory( const TQCString& trashDir_c ) const;
    bool checkTrashSubdirs( const TQCString& trashDir_c ) const;
    TQString trashForMountPoint( const TQString& topdir, bool createIfNeeded ) const;
    static TQString makeRelativePath( const TQString& topdir, const TQString& path );

private slots:
    void jobFinished(TDEIO::Job *job);
    void checkCopyCancellation();

private:
    /// Last error code stored in class to simplify API.
    /// Note that this means almost no method can be const.
    int m_lastErrorCode;
    TQString m_lastErrorMessage;

    enum { InitToBeDone, InitOK, InitError } m_initStatus;

    // A "trash directory" is a physical directory on disk,
    // e.g. $HOME/.local/share/Trash/$uid or /mnt/foo/.Trash/$uid
    // It has an id (number) and a path.
    // The home trash has id 0.
    mutable TrashDirMap m_trashDirectories; // id -> path of trash directory
    mutable TrashDirMap m_topDirectories; // id -> $topdir of partition
    mutable int m_lastId;
    dev_t m_homeDevice;
    mutable bool m_trashDirectoriesScanned;
    int m_mibEnum;

    TDESimpleConfig m_config;
    TDEIO::CopyJob* m_activeCopyJob;
    const TDEIO::SlaveBase* m_copyCancellationSource;
    TQTimer m_copyCancellationTimer;

    // We don't cache any data related to the trashed files.
    // Another tdeioslave could change that behind our feet.
    // If we want to start caching data - and avoiding some race conditions -,
    // we should turn this class into a kded module and use DCOP to talk to it
    // from the tdeioslave.
};

#endif
