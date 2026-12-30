// POCA Copyright (c) 2026, The Regents of The University of Colorado
/* This file is part of POCA, under the GNU General Public License version 3. */

#include "PokyLock.h"
#include "PokyFile.h" // Error
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/mount.h>
#else
#include <sys/vfs.h>
#endif
#endif

using namespace Poky;

void (*Poky::g_writeStep)( const char* ) = 0;

static void step( const char* name )
{
	if( g_writeStep )
		g_writeStep( name );
}

//////////////////////////////////////////////////////////////////////////////
// Locks

namespace
{
	struct Held
	{
#ifdef _WIN32
		HANDLE handle;
#else
		int fd;
#endif
		QWeakPointer<Lock> lock;
	};
}
// One descriptor for each locked file of this process.
static QHash<QString,Held> s_held;

// The real path, also of a file that does not exist yet.
static QString canonical( const QString& path )
{
	const QFileInfo info( path );
	const QString real = info.canonicalFilePath();
	if( !real.isEmpty() )
		return real;
	const QString dir = QFileInfo( info.absolutePath() ).canonicalFilePath();
	return ( dir.isEmpty() ? info.absolutePath() : dir ) + "/" + info.fileName();
}

Lock::Ref Lock::acquire( const QString& path, QString* why, bool* busy )
{
	if( busy )
		*busy = false;
	const QString key = canonical( path );
	if( s_held.contains( key ) )
	{
		const Ref ref = s_held[key].lock.toStrongRef();
		if( ref )
			return ref;
	}
	const QString file = key + ".lock";
	Held h;
#ifdef _WIN32
	h.handle = CreateFileW( reinterpret_cast<const wchar_t*>( QDir::toNativeSeparators( file ).utf16() ),
		GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS,
		FILE_ATTRIBUTE_NORMAL, NULL );
	if( h.handle == INVALID_HANDLE_VALUE ) // another user's: lock it read-only
		h.handle = CreateFileW( reinterpret_cast<const wchar_t*>( QDir::toNativeSeparators( file ).utf16() ),
			GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
			FILE_ATTRIBUTE_NORMAL, NULL );
	if( h.handle == INVALID_HANDLE_VALUE )
	{
		if( why )
			*why = QString( "the lock file %1 cannot be opened" ).arg( file );
		return Ref();
	}
	OVERLAPPED at = {};
	at.Offset = 0x7FFFFFFF;
	if( !LockFileEx( h.handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &at ) )
	{
		const DWORD err = GetLastError();
		const bool held = err == ERROR_LOCK_VIOLATION || err == ERROR_IO_PENDING;
		CloseHandle( h.handle );
		if( busy )
			*busy = held;
		if( why )
			*why = held ? QString( "%1 is open in another program" ).arg( key )
				: QString( "%1 cannot be locked" ).arg( key );
		return Ref();
	}
#else
	h.fd = ::open( QFile::encodeName( file ).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0666 );
	if( h.fd < 0 ) // another user's: lock it through a read-only descriptor
		h.fd = ::open( QFile::encodeName( file ).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC );
	if( h.fd < 0 )
	{
		if( why )
			*why = QString( "the lock file %1 cannot be opened" ).arg( file );
		return Ref();
	}
	if( ::flock( h.fd, LOCK_EX | LOCK_NB ) != 0 )
	{
		const int err = errno;
		::close( h.fd );
		if( busy )
			*busy = err == EWOULDBLOCK;
		if( why )
			*why = err == EWOULDBLOCK ? QString( "%1 is open in another program" ).arg( key )
				: QString( "%1 cannot be locked" ).arg( key );
		return Ref();
	}
#endif
	const Ref ref( new Lock( key ) );
	h.lock = ref;
	s_held.insert( key, h );
	return ref;
}

Lock::~Lock()
{
	if( !s_held.contains( d_key ) )
		return;
	const Held h = s_held.take( d_key );
#ifdef _WIN32
	CloseHandle( h.handle );
#else
	::close( h.fd );
#endif
}

bool Lock::localFileSystem( const QString& path )
{
	const QString dir = QFileInfo( canonical( path ) ).absolutePath();
#ifdef _WIN32
	const QString native = QDir::toNativeSeparators( dir );
	if( native.startsWith( "\\\\" ) )
		return false;
	const UINT type = GetDriveTypeW( reinterpret_cast<const wchar_t*>( ( native.left( 2 ) + "\\" ).utf16() ) );
	return type == DRIVE_FIXED || type == DRIVE_REMOVABLE || type == DRIVE_RAMDISK;
#else
	struct statfs s;
	if( ::statfs( QFile::encodeName( dir ).constData(), &s ) != 0 )
		return false;
#ifdef __APPLE__
	return ( s.f_flags & MNT_LOCAL ) != 0;
#else
	switch( quint32( s.f_type ) )
	{
	case 0xEF53:		// ext2, ext3, ext4
	case 0x58465342:	// XFS
	case 0x9123683E:	// Btrfs
	case 0x01021994:	// tmpfs
	case 0xF2F52010:	// F2FS
	case 0x2FC12FC1:	// ZFS
	case 0x794C7630:	// overlayfs
		return true;
	default:
		return false;
	}
#endif
#endif
}

//////////////////////////////////////////////////////////////////////////////
// Files

QByteArray Poky::sha256( const QByteArray& data )
{
	return QCryptographicHash::hash( data, QCryptographicHash::Sha256 ).toHex();
}

static bool readFile( const QString& path, QByteArray& data )
{
	QFile f( path );
	if( !f.open( QIODevice::ReadOnly ) )
		return false;
	data = f.readAll();
	return f.error() == QFileDevice::NoError;
}

static QByteArray mustRead( const QString& path )
{
	QByteArray data;
	if( !readFile( path, data ) )
		throw Error( QString( "Cannot read %1" ).arg( path ) );
	return data;
}

// Writes and flushes to the disk.
static void writeDurably( const QString& path, const QByteArray& data )
{
	QFile f( path );
	bool ok = f.open( QIODevice::WriteOnly | QIODevice::Truncate ) &&
		f.write( data ) == data.size() && f.flush();
#ifdef _WIN32
	ok = ok && _commit( f.handle() ) == 0;
#else
	ok = ok && ::fsync( f.handle() ) == 0;
#endif
	if( !ok )
		throw Error( QString( "Cannot write %1" ).arg( path ) );
}

// Makes renames and removals in a folder durable.
static void syncDir( const QString& dir )
{
#ifdef _WIN32
	Q_UNUSED( dir ); // MoveFileExW is asked to write through
#else
	const int fd = ::open( QFile::encodeName( dir ).constData(), O_RDONLY );
	if( fd >= 0 )
	{
		::fsync( fd );
		::close( fd );
	}
#endif
}

static void replaceFile( const QString& from, const QString& to )
{
#ifdef _WIN32
	const bool ok = MoveFileExW( reinterpret_cast<const wchar_t*>( QDir::toNativeSeparators( from ).utf16() ),
		reinterpret_cast<const wchar_t*>( QDir::toNativeSeparators( to ).utf16() ),
		MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH );
#else
	const bool ok = ::rename( QFile::encodeName( from ).constData(), QFile::encodeName( to ).constData() ) == 0;
#endif
	if( !ok )
		throw Error( QString( "Cannot replace %1" ).arg( to ) );
	syncDir( QFileInfo( to ).absolutePath() );
}

// A new, empty temporary beside path. Exclusive: a file that has a name like it
// is somebody else's.
static QString newTemporary( const QString& path )
{
	for( int i = 0; ; i++ )
	{
		const QString name = QString( "%1.poca-new-%2-%3" ).arg( path )
			.arg( QCoreApplication::applicationPid() ).arg( i );
		QFile f( name );
		if( f.open( QIODevice::WriteOnly | QIODevice::NewOnly ) )
			return name;
		if( !QFileInfo::exists( name ) && !QFileInfo( name ).isSymLink() )
			throw Error( QString( "Cannot write %1" ).arg( name ) );
	}
}

static void writeAtomically( const QString& path, const QByteArray& data )
{
	const QString temp = newTemporary( path );
	try
	{
		writeDurably( temp, data );
		replaceFile( temp, path );
	}catch( ... )
	{
		QFile::remove( temp );
		throw;
	}
}

static bool hardLinked( const QString& path )
{
#ifdef _WIN32
	Q_UNUSED( path );
	return false;
#else
	struct stat s;
	return ::stat( QFile::encodeName( path ).constData(), &s ) == 0 && s.st_nlink > 1;
#endif
}

// The content is still what was read.
static void unchangedSince( const Change& c )
{
	QByteArray now;
	const bool exists = QFileInfo::exists( c.path );
	if( exists != c.existed || ( exists && ( !readFile( c.path, now ) || sha256( now ) != sha256( c.before ) ) ) )
		throw Error( QString( "%1 changed on disk since it was read. Nothing was saved." ).arg( c.path ) );
}

//////////////////////////////////////////////////////////////////////////////
// Recovery

static const char* s_record = "poky-recovery 1";
static const char* s_pointer = "poky-recovery-pointer 1";

namespace
{
	struct Entry
	{
		QByteArray before, after; // hashes, before is "-" for a new file
		QString backup, path;
	};
}

static void removeFile( const QString& path )
{
	if( QFileInfo::exists( path ) && !QFile::remove( path ) )
		throw Error( QString( "Cannot remove %1" ).arg( path ) );
	syncDir( QFileInfo( path ).absolutePath() );
}

QString Poky::pendingRecord( const QString& path )
{
	const QString marker = canonical( path ) + ".recovery";
	if( !QFileInfo::exists( marker ) )
		return QString();
	QByteArray data;
	if( !readFile( marker, data ) )
		return marker;
	const QList<QByteArray> lines = data.split( '\n' );
	if( lines.first() != s_pointer || lines.size() < 2 )
		return marker;
	const QString record = QDir::cleanPath( QDir( QFileInfo( marker ).path() ).absoluteFilePath(
		QString::fromUtf8( lines[1] ) ) );
	return QFileInfo::exists( record ) ? record : QString();
}

// Removes the temporaries of an interrupted save: the files named like one that
// hold exactly what the record promises. Any other file is somebody else's.
static void removeTemporaries( const QString& path, const QByteArray& after )
{
	const QFileInfo info( path );
	const QDir dir( info.path() );
	const QString prefix = info.fileName() + ".poca-new";
	foreach( const QString& name, dir.entryList( QDir::Files | QDir::Hidden ) )
	{
		QByteArray data;
		if( name.startsWith( prefix ) && readFile( dir.filePath( name ), data ) && sha256( data ) == after )
			removeFile( dir.filePath( name ) );
	}
}

// POKY's generations have numbered backups and go when the save is over, here as
// after a save in POKY. POCA's ("<n>-<name>") are its history and stay. Older
// builds of POKY made the backups, and .BAK, as hard links of the files: left
// there, such a second name would stop every later save. Only names that the
// save made are removed; a hard link of the user's stays, and still counts.
static void removePokyBackups( const QString& record, const QString& generation,
	const QList<Entry>& entries )
{
	const QDir dir( QFileInfo( record ).path() );
	QString home = QFileInfo( record ).fileName();
	home.chop( int( qstrlen( ".recovery" ) ) );
	const QString relative = dir.relativeFilePath( generation );
	if( !relative.startsWith( home + ".generations/" ) || relative.count( '/' ) != 1 ||
		relative.endsWith( "/.." ) )
		return;
	bool poky = false;
	foreach( const Entry& e, entries )
	{
		const QString name = QFileInfo( e.backup ).fileName();
		bool number = false;
		name.toUInt( &number );
		if( !number || e.backup != generation + "/" + name )
			continue;
		poky = true;
#ifndef _WIN32
		struct stat file, previous;
		if( ::lstat( QFile::encodeName( e.path ).constData(), &file ) == 0 && S_ISREG( file.st_mode ) &&
			::lstat( QFile::encodeName( e.path + ".BAK" ).constData(), &previous ) == 0 &&
			file.st_dev == previous.st_dev && file.st_ino == previous.st_ino )
			removeFile( e.path + ".BAK" );
#endif
		QByteArray data;
		const QFileInfo backup( e.backup );
		if( backup.isFile() && !backup.isSymLink() && readFile( e.backup, data ) && sha256( data ) == e.before )
			removeFile( e.backup );
	}
	if( poky && QDir().rmdir( generation ) ) // only if empty
		QDir().rmdir( QFileInfo( generation ).path() );
}

bool Poky::recover( const QString& path )
{
	const QString marker = canonical( path ) + ".recovery";
	QByteArray data;
	if( !QFileInfo::exists( marker ) )
		return false;
	data = mustRead( marker );
	QString recordPath = marker;
	QList<QByteArray> lines = data.split( '\n' );
	if( lines.first() == s_pointer && lines.size() > 1 )
	{
		recordPath = QDir::cleanPath( QDir( QFileInfo( marker ).path() ).absoluteFilePath(
			QString::fromUtf8( lines[1] ) ) );
		if( !QFileInfo::exists( recordPath ) )
		{
			removeFile( marker ); // the generation it belonged to is complete
			return false;
		}
		data = mustRead( recordPath );
		lines = data.split( '\n' );
	}
	// The way out of a record that blocks the open: the user removes it.
	const QString wayOut = QString( "\nTo open the files as they are now, move this recovery record "
		"somewhere else:\n%1" ).arg( recordPath );
	const QString damaged = QString( "%1 is a recovery record that cannot be read. "
		"Nothing was opened or changed." ).arg( recordPath ) + wayOut;
	if( lines.size() < 4 || lines.first() != s_record || !lines[1].startsWith( "generation " ) )
		throw Error( damaged );
	const QDir dir( QFileInfo( recordPath ).path() );
	const QString generation = dir.absoluteFilePath( QString::fromUtf8( lines[1].mid( 11 ) ) );
	QList<Entry> entries;
	bool ended = false;
	for( int i = 2; i < lines.size() && !ended; i++ )
	{
		const QByteArray& l = lines[i];
		if( l == "end" )
			ended = true;
		else
		{
			// "file before after backup path", the path may hold spaces
			QList<QByteArray> w = l.split( ' ' );
			if( w.size() < 5 || w[0] != "file" )
				throw Error( damaged );
			Entry e;
			e.before = w[1];
			e.after = w[2];
			e.backup = w[3] == "-" ? QString() : generation + "/" + QString::fromUtf8( w[3] );
			e.path = QDir::cleanPath( dir.absoluteFilePath( QString::fromUtf8( w.mid( 4 ).join( ' ' ) ) ) );
			entries.append( e );
		}
	}
	if( !ended || entries.isEmpty() )
		throw Error( damaged );

	QList<Lock::Ref> locks;
	foreach( const Entry& e, entries )
	{
		// Only another holder stops it: where locking does not work, the
		// recovery runs without a lock, as in POKY.
		QString why;
		bool busy = false;
		const Lock::Ref lock = Lock::acquire( e.path, &why, &busy );
		if( !lock && busy )
			throw Error( QString( "A save of this project was interrupted and cannot be undone now: %1." ).arg( why ) );
		locks.append( lock );
	}

	// First look at everything, then change.
	QList<QByteArray> now;
	bool complete = true;
	foreach( const Entry& e, entries )
	{
		QByteArray bytes;
		QByteArray hash = "-";
		if( QFileInfo::exists( e.path ) )
		{
			bytes = mustRead( e.path );
			hash = sha256( bytes );
		}
		if( hash != e.before && hash != e.after )
			throw Error( QString( "A save of this project was interrupted, and %1 was changed afterwards. "
				"Nothing was opened or changed. The files from before the save are in %2." )
				.arg( e.path, generation ) + wayOut );
		complete = complete && hash == e.after;
		now.append( hash );
	}
	if( !complete )
	{
		QList<QByteArray> old;
		for( int i = 0; i < entries.size(); i++ )
		{
			const Entry& e = entries[i];
			old.append( QByteArray() );
			if( now[i] == e.before || e.before == "-" )
				continue;
			if( !readFile( e.backup, old.last() ) || sha256( old.last() ) != e.before )
				throw Error( QString( "The backup %1 is missing or damaged. Nothing was opened or changed." )
					.arg( e.backup ) + wayOut );
		}
		for( int i = 0; i < entries.size(); i++ )
		{
			const Entry& e = entries[i];
			if( now[i] == e.before )
				continue;
			if( e.before == "-" )
				removeFile( e.path );
			else
			{
				const QFile::Permissions perm = QFile::permissions( e.path );
				const QString temp = newTemporary( e.path );
				writeDurably( temp, old[i] );
				QFile::setPermissions( temp, perm );
				replaceFile( temp, e.path );
			}
			step( "restored" );
		}
	}
	foreach( const Entry& e, entries )
		removeTemporaries( e.path, e.after );
	removePokyBackups( recordPath, generation, entries );
	removeFile( recordPath );
	foreach( const Entry& e, entries )
		if( e.path + ".recovery" != recordPath )
			removeFile( e.path + ".recovery" );
	return true;
}

//////////////////////////////////////////////////////////////////////////////
// Writing

void Poky::writeGeneration( const QString& projPath, const QList<Change>& changes,
	const QList<Change>& unchanged )
{
	if( changes.isEmpty() )
		return;
	const QString proj = canonical( projPath );
	const QDir dir( QFileInfo( proj ).path() );
	const QString record = proj + ".recovery";

	QList<Lock::Ref> locks;
	QStringList paths;
	foreach( const Change& c, changes )
		paths << canonical( c.path );
	foreach( const QString& path, QStringList( paths ) << proj )
	{
		QString why;
		const Lock::Ref lock = Lock::acquire( path, &why );
		if( !lock )
			throw Error( why + ". Nothing was saved." );
		if( !Lock::localFileSystem( path ) )
			throw Error( QString( "%1 is not on a local disk, so it cannot be locked safely. Nothing was saved." ).arg( path ) );
		const QString pending = pendingRecord( path );
		if( !pending.isEmpty() )
			throw Error( QString( "%1 has an interrupted save. Nothing was saved.\n"
				"Open the project again, or move this recovery record somewhere else:\n%2" ).arg( path, pending ) );
		locks.append( lock );
	}
	for( int i = 0; i < changes.size(); i++ )
	{
		if( paths[i] == proj && i != changes.size() - 1 )
			throw Error( "The project file has to be written last. Nothing was saved." );
		if( hardLinked( paths[i] ) )
			throw Error( QString( "%1 has more than one name (a hard link). Nothing was saved." ).arg( paths[i] ) );
		unchangedSince( changes[i] );
	}
	foreach( const Change& c, unchanged )
		unchangedSince( c );

	const QString generation = QFileInfo( proj ).fileName() + ".generations/" +
		QDateTime::currentDateTimeUtc().toString( "yyyyMMdd-HHmmss-zzz" ) +
		"-" + QString::number( QCoreApplication::applicationPid() );
	const QString gen = dir.absoluteFilePath( generation );
	if( !QDir().mkpath( gen ) )
		throw Error( QString( "Cannot create %1. Nothing was saved." ).arg( gen ) );

	QByteArray text = QByteArray( s_record ) + "\ngeneration " + generation.toUtf8() + "\n";
	QStringList temps; // the ones made here
	try
	{
		for( int i = 0; i < changes.size(); i++ )
		{
			const Change& c = changes[i];
			// no spaces: the fields of the record are separated by them
			const QString backup = c.existed ?
				QString::number( i ) + "-" + QFileInfo( paths[i] ).fileName().replace( ' ', '_' ) : "-";
			if( c.existed )
				writeDurably( gen + "/" + backup, c.before );
			const QString temp = newTemporary( paths[i] );
			temps << temp;
			writeDurably( temp, c.after );
			if( c.existed )
				QFile::setPermissions( temp, QFile::permissions( paths[i] ) );
			const QByteArray written = mustRead( temp );
			if( written != c.after )
				throw Error( QString( "%1 does not read back as written. Nothing was saved." ).arg( temp ) );
			if( c.check )
				c.check( written );
			text += "file " + ( c.existed ? sha256( c.before ) : QByteArray( "-" ) ) + " " + sha256( c.after ) +
				" " + backup.toUtf8() + " " + dir.relativeFilePath( paths[i] ).toUtf8() + "\n";
			step( "temporary" );
		}
		syncDir( gen );
		step( "temporaries" );
		foreach( const Change& c, changes )
			unchangedSince( c );
		foreach( const Change& c, unchanged )
			unchangedSince( c );
		writeAtomically( record, text + "end\n" );
	}catch( ... )
	{
		foreach( const QString& temp, temps )
			QFile::remove( temp );
		throw;
	}

	// From here on the record undoes whatever was done.
	try
	{
		step( "record" );
		foreach( const QString& path, paths )
			if( path != proj )
				writeAtomically( path + ".recovery", QByteArray( s_pointer ) + "\n" +
					QDir( QFileInfo( path ).path() ).relativeFilePath( record ).toUtf8() + "\n" );
		step( "pointers" );
		for( int i = 0; i < paths.size(); i++ )
		{
			replaceFile( temps[i], paths[i] );
			step( "replaced" );
		}
		removeFile( record );
	}catch( Error& e )
	{
		try
		{
			recover( proj );
		}catch( Error& r )
		{
			throw Error( e.msg() + "\n" + r.msg() );
		}
		throw Error( e.msg() + ". The files were put back as they were." );
	}
	step( "complete" );
	foreach( const QString& path, paths )
		if( path != proj )
			QFile::remove( path + ".recovery" );
}
