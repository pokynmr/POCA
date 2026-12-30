// POCA Copyright (c) 2026, The Regents of The University of Colorado
/* This file is part of POCA, under the GNU General Public License version 3. */

// Locks and generation writes of CARA/PokyLock with real second processes,
// including processes that die in the middle of a save. Build with lock.pro.
// All files are written by this test into a temporary folder. Needs a C
// compiler for fsfault.c, which plays a volume without locks or a network one.
// macOS and Linux only.
#include <PokyFile.h>
#include <PokyLock.h>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

using namespace Poky;

static int s_failed = 0;
static void check( bool ok, const char* what )
{
	std::printf( "%s %s\n", ok ? "ok  " : "FAIL", what );
	std::fflush( stdout );
	if( !ok )
		s_failed++;
}
static QByteArray read( const QString& path )
{
	QFile f( path );
	return f.open( QIODevice::ReadOnly ) ? f.readAll() : QByteArray();
}
static void write( const QString& path, const QByteArray& data )
{
	QDir().mkpath( QFileInfo( path ).path() );
	QFile f( path );
	if( f.open( QIODevice::WriteOnly | QIODevice::Truncate ) )
		f.write( data );
}

// The project of the test: two save files, a new sidecar file, the .proj.
static QStringList files( const QString& dir )
{
	return { dir + "/Save/a.save", dir + "/Save/b b.save", dir + "/Projects/p.poca/map.json",
		dir + "/Projects/p.proj" };
}
static void fixture( const QString& dir )
{
	QDir( dir ).removeRecursively();
	const QStringList f = files( dir );
	write( f[0], "old a\n" );
	write( f[1], "old b\n" );
	write( f[3], "old proj\n" );
	QDir().mkpath( dir + "/Projects/p.poca" );
}
static QList<Change> changes( const QString& dir )
{
	const QStringList f = files( dir );
	const char* after[] = { "new a\n", "new b\n", "new map\n", "new proj\n" };
	QList<Change> res;
	for( int i = 0; i < 4; i++ )
	{
		Change c;
		c.path = f[i];
		c.existed = QFileInfo::exists( f[i] );
		c.before = read( f[i] );
		c.after = after[i];
		res.append( c );
	}
	return res;
}
static bool isOld( const QString& dir )
{
	const QStringList f = files( dir );
	return read( f[0] ) == "old a\n" && read( f[1] ) == "old b\n" && !QFileInfo::exists( f[2] ) &&
		read( f[3] ) == "old proj\n";
}
static bool isNew( const QString& dir )
{
	const QStringList f = files( dir );
	return read( f[0] ) == "new a\n" && read( f[1] ) == "new b\n" && read( f[2] ) == "new map\n" &&
		read( f[3] ) == "new proj\n";
}
static bool noMarkers( const QString& dir )
{
	foreach( const QString& f, files( dir ) )
	{
		const QFileInfo info( f );
		if( QFileInfo::exists( f + ".recovery" ) ||
			!QDir( info.path() ).entryList( { info.fileName() + ".poca-new*" }, QDir::Files ).isEmpty() )
			return false;
	}
	return true;
}

//////////////////////////////////////////////////////////////////////////////
// The second process: hold, try, save, recover

static const char* s_at = 0;
static int s_count = 0;
static void dieAt( const char* step )
{
	if( std::strcmp( step, s_at ) == 0 && --s_count == 0 )
		std::_Exit( 9 ); // no destructors, no cleanup: a crash
}

static int child( const QStringList& args )
{
	const QString what = args[1], path = args[2];
	if( what == "try" )
	{
		QString why;
		bool busy = true;
		const Lock::Ref lock = Lock::acquire( path, &why, &busy );
		std::printf( "%s\n", why.toUtf8().constData() );
		return lock ? 0 : busy ? 3 : 4;
	}
	if( what == "hold" )
	{
		const Lock::Ref lock = Lock::acquire( path );
		std::printf( lock ? "held\n" : "refused\n" );
		std::fflush( stdout );
		std::getchar(); // until the parent closes or kills
		return 0;
	}
	if( what == "gen" )
	{
		// gen <proj> <step> <n> <file>...: appends a line to each file in one
		// generation and dies at the step. Used to test POKY's recovery.
		static QByteArray at;
		at = args[3].toLatin1();
		s_at = at.constData();
		s_count = args[4].toInt();
		g_writeStep = dieAt;
		QList<Lock::Ref> locks;
		QList<Change> list;
		for( int i = 5; i < args.size(); i++ )
		{
			locks << Lock::acquire( args[i] );
			Change c;
			c.path = QFileInfo( args[i] ).canonicalFilePath();
			c.before = read( c.path );
			c.after = c.before + "written by the generation\n";
			list << c;
		}
		try
		{
			writeGeneration( path, list, QList<Change>() );
		}catch( Error& e )
		{
			std::printf( "%s\n", e.msg().toUtf8().constData() );
			return 2;
		}
		return 0;
	}
	const QString proj = path + "/Projects/p.proj";
	static QByteArray at;
	if( args.size() > 3 )
	{
		at = args[3].toLatin1();
		s_at = at.constData();
		s_count = args[4].toInt();
		g_writeStep = dieAt;
	}
	try
	{
		if( what == "save" )
		{
			QList<Lock::Ref> locks;
			foreach( const QString& f, files( path ) )
				locks << Lock::acquire( f );
			writeGeneration( proj, changes( path ), QList<Change>() );
		}else // recover: "path" is the folder, open the file named
		{
			const QString open = args.size() > 5 ? args[5] : proj;
			bool busy = false;
			const Lock::Ref lock = Lock::acquire( open, 0, &busy );
			if( !lock && busy )
				return 3;
			recover( open );
		}
	}catch( Error& e )
	{
		std::printf( "%s\n", e.msg().toUtf8().constData() );
		return 2;
	}
	return 0;
}

static int names( const QString& path )
{
	struct stat s;
	return ::stat( QFile::encodeName( path ).constData(), &s ) == 0 ? int( s.st_nlink ) : 0;
}
static bool hardLink( const QString& from, const QString& to )
{
	return ::link( QFile::encodeName( from ).constData(), QFile::encodeName( to ).constData() ) == 0;
}

static QString a_temp( const QString& path ) { return path + ".poca-new-1"; }

// What an older POKY leaves if it dies after replacing a.save: the backups and
// .BAK are hard links, "b b.save" and the .proj are still the linked files. The
// user has a second name of the .proj.
static void deadPoky( const QString& dir )
{
	fixture( dir );
	const QStringList f = files( dir ), saved = { f[0], f[1], f[3] };
	const QString gen = f[3] + ".generations/20260101-000000-000-1";
	QDir().mkpath( gen );
	const char* after[] = { "new a\n", "old b\n", "new proj\n" }; // b is unchanged
	QByteArray text = "poky-recovery 1\ngeneration p.proj.generations/20260101-000000-000-1\n";
	for( int i = 0; i < 3; i++ )
	{
		const QString n = QString::number( i );
		hardLink( saved[i], gen + "/" + n );
		hardLink( saved[i], saved[i] + ".BAK" );
		text += "file " + sha256( read( saved[i] ) ) + " " + sha256( after[i] ) + " " + n.toUtf8() + " " +
			QDir( dir + "/Projects" ).relativeFilePath( saved[i] ).toUtf8() + "\n";
	}
	write( f[3] + ".recovery", text + "end\n" );
	write( a_temp( f[0] ), "new a\n" );
	::rename( QFile::encodeName( a_temp( f[0] ) ).constData(), QFile::encodeName( f[0] ).constData() );
	hardLink( f[3], dir + "/user's link" );
}

static int run( const QStringList& args, QByteArray* out = 0 )
{
	QProcess p;
	p.start( QCoreApplication::applicationFilePath(), args );
	p.waitForFinished();
	if( out )
		*out = p.readAllStandardOutput();
	return p.exitCode();
}

// Runs the child with fsfault.c loaded and the named fault switched on.
static QString s_fault;
static int runFaulty( const char* fault, const QStringList& args, QByteArray* out = 0 )
{
#ifdef __APPLE__
	const char* preload = "DYLD_INSERT_LIBRARIES";
#else
	const char* preload = "LD_PRELOAD";
#endif
	qputenv( preload, s_fault.toLocal8Bit() );
	qputenv( fault, "1" );
	const int status = run( args, out );
	qunsetenv( preload );
	qunsetenv( fault );
	return status;
}

static bool throws( const std::function<void()>& f, const char* word )
{
	try
	{
		f();
	}catch( Error& e )
	{
		return e.msg().contains( word );
	}
	return false;
}

int main( int argc, char** argv )
{
	QCoreApplication app( argc, argv );
	if( argc > 1 )
		return child( app.arguments() );

	QTemporaryDir tmp;
	const QString dir = QDir( tmp.path() ).canonicalPath() + "/in";
	const QString proj = dir + "/Projects/p.proj", a = dir + "/Save/a.save";

	std::printf( "-- two processes\n" );
	fixture( dir );
	check( Lock::localFileSystem( proj ), "the temporary folder is a local disk" );
	{
		const Lock::Ref first = Lock::acquire( a ), again = Lock::acquire( a );
		check( first && again == first, "one process may take it twice" );
		check( run( { "try", a } ) == 3, "another process is refused" );
		QFile::link( a, dir + "/link.save" );
		check( run( { "try", dir + "/link.save" } ) == 3, "also through a symbolic link" );
	}
	check( run( { "try", a } ) == 0, "free after release; the lock file stays" );
	check( QFileInfo::exists( a + ".lock" ), "the lock file is not deleted" );
	{
		QProcess holder;
		holder.start( QCoreApplication::applicationFilePath(), { "hold", a } );
		holder.waitForReadyRead();
		check( holder.readLine().trimmed() == "held" && !Lock::acquire( a ), "held by a live process" );
		holder.kill();
		holder.waitForFinished();
		check( bool( Lock::acquire( a ) ), "free after that process was killed" );
	}
	{
		// a lock file of another user: read-only for us, and still a lock
		const QString lockFile = a + ".lock";
		const QFile::Permissions was = QFile::permissions( lockFile );
		QFile::setPermissions( lockFile, QFileDevice::ReadOwner );
		const Lock::Ref mine = Lock::acquire( a );
		check( mine && run( { "try", a } ) == 3, "a read-only lock file still excludes" );
		QFile::setPermissions( lockFile, was );
	}
	{
		QProcess holder;
		holder.start( QCoreApplication::applicationFilePath(), { "hold", dir + "/Save/b b.save" } );
		holder.waitForReadyRead();
		QList<Lock::Ref> mine = { Lock::acquire( a ), Lock::acquire( proj ) };
		check( throws( [&]() { writeGeneration( proj, changes( dir ), {} ); }, "another program" ) && isOld( dir ),
			"no save while one save file is open elsewhere" );
		holder.closeWriteChannel();
		holder.waitForFinished();
	}

	std::printf( "-- a complete save\n" );
	fixture( dir );
	check( run( { "save", dir } ) == 0 && isNew( dir ) && noMarkers( dir ), "all four files written" );
	const QStringList gens = QDir( proj + ".generations" ).entryList( QDir::Dirs | QDir::NoDotAndDotDot );
	check( gens.size() == 1 && read( proj + ".generations/" + gens.value( 0 ) + "/0-a.save" ) == "old a\n" &&
		read( proj + ".generations/" + gens.value( 0 ) + "/1-b_b.save" ) == "old b\n",
		"the generation backup is kept" );

	std::printf( "-- refused saves change nothing\n" );
	{
		fixture( dir );
		QList<Change> c = changes( dir );
		write( a, "someone else\n" );
		check( throws( [&]() { writeGeneration( proj, c, {} ); }, "changed on disk" ) &&
			read( a ) == "someone else\n" && read( proj ) == "old proj\n", "a file changed since it was read" );
		fixture( dir );
		c = changes( dir );
		c[1].check = []( const QByteArray& ) { throw Error( "not parsed" ); };
		check( throws( [&]() { writeGeneration( proj, c, {} ); }, "not parsed" ) && isOld( dir ) && noMarkers( dir ),
			"a temporary that does not parse" );
		c = changes( dir );
		c[1].check = [&]( const QByteArray& ) { write( a, "raced\n" ); };
		check( throws( [&]() { writeGeneration( proj, c, {} ); }, "changed on disk" ) && read( a ) == "raced\n" &&
			read( proj ) == "old proj\n" && noMarkers( dir ), "a file changed while the temporaries were written" );
	}

	std::printf( "-- a crash at each place, then another process opens\n" );
	const struct { const char* step; int n; bool markers; } crash[] = {
		{ "temporary", 1, false }, { "temporary", 4, false }, { "temporaries", 1, false },
		{ "record", 1, true }, { "pointers", 1, true }, { "replaced", 1, true }, { "replaced", 2, true },
		{ "replaced", 3, true }, { "replaced", 4, true }, { "complete", 1, false } };
	for( const auto& c : crash )
	{
		fixture( dir );
		const int status = run( { "save", dir, c.step, QString::number( c.n ) } );
		const bool record = QFileInfo::exists( proj + ".recovery" );
		const int recovered = run( { "recover", dir } );
		// Before the record nothing was replaced; once all files are new the
		// save counts as complete, else the old files come back.
		const bool done = std::strcmp( c.step, "complete" ) == 0 ||
			( std::strcmp( c.step, "replaced" ) == 0 && c.n == 4 );
		const QByteArray what = QByteArray( "crash at " ) + c.step + " " + QByteArray::number( c.n ) +
			( done ? ": the new files stay" : ": the old files are there" );
		check( status == 9 && record == c.markers && recovered == 0 && ( done ? isNew( dir ) : isOld( dir ) ) &&
			!QFileInfo::exists( proj + ".recovery" ), what.constData() );
	}

	s_fault = tmp.path() + "/fsfault.lib";
	check( QProcess::execute( "cc", {
#ifdef __APPLE__
		"-dynamiclib",
#else
		"-shared", "-fPIC", "-ldl",
#endif
		"-o", s_fault, QFileInfo( __FILE__ ).absolutePath() + "/fsfault.c" } ) == 0, "fsfault.c builds" );

	std::printf( "-- locking does not work: not the same as held by another\n" );
	{
		fixture( dir );
		QByteArray out;
		check( runFaulty( "POCA_TEST_NOFLOCK", { "try", a }, &out ) == 4 && out.contains( "cannot be locked" ),
			"no flock: not busy" );
		runFaulty( "POCA_TEST_NOFLOCK", { "save", dir }, &out );
		check( out.contains( "Nothing was saved" ) && isOld( dir ), "no flock: no update in place" );
		run( { "save", dir, "replaced", "2" } );
		check( runFaulty( "POCA_TEST_NOFLOCK", { "recover", dir }, &out ) == 0 && isOld( dir ) && noMarkers( dir ),
			"no flock: an interrupted save is still undone" );
		if( ::geteuid() != 0 )
		{
			fixture( dir );
			run( { "save", dir, "replaced", "2" } );
			const QByteArray lockFile = QFile::encodeName( a + ".lock" );
			::chmod( lockFile.constData(), 0 );
			check( run( { "try", a }, &out ) == 4 && out.contains( "cannot be opened" ),
				"a lock file that cannot be opened: not busy" );
			check( run( { "recover", dir } ) == 0 && isOld( dir ) && noMarkers( dir ),
				"a lock file that cannot be opened: an interrupted save is still undone" );
			::chmod( lockFile.constData(), 0644 );
		}
	}
	{
		fixture( dir );
		runFaulty( "POCA_TEST_NETWORK", { "save", dir }, 0 );
		QByteArray out;
		runFaulty( "POCA_TEST_NETWORK", { "save", dir }, &out );
		check( out.contains( "not on a local disk" ) && isOld( dir ), "no update in place on a network volume" );
		fixture( dir );
		const QByteArray other = QFile::encodeName( dir + "/other name" );
		check( ::link( QFile::encodeName( a ).constData(), other.constData() ) == 0, "a second name made" );
		const QList<Lock::Ref> mine = { Lock::acquire( a ), Lock::acquire( proj ) };
		check( throws( [&]() { writeGeneration( proj, changes( dir ), {} ); }, "hard link" ) && isOld( dir ),
			"no save of a file with two names" );
	}

	std::printf( "-- a recovery record that waits when a save starts\n" );
	{
		fixture( dir );
		const QList<Lock::Ref> mine = { Lock::acquire( a ), Lock::acquire( proj ) };
		write( proj + ".recovery", "poky-recovery 1\n" );
		check( throws( [&]() { writeGeneration( proj, changes( dir ), {} ); },
			( "move this recovery record somewhere else:\n" + proj + ".recovery" ).toUtf8().constData() ) &&
			isOld( dir ), "refused, and the record is named" );
		write( a + ".recovery", "poky-recovery-pointer 1\n../Projects/p.proj.recovery\n" );
		QFile::remove( proj + ".recovery" );
		check( pendingRecord( a ).isEmpty(), "a pointer whose record is gone does not count" );
		write( dir + "/Projects/other.proj.recovery", "poky-recovery 1\n" );
		write( a + ".recovery", "poky-recovery-pointer 1\n../Projects/other.proj.recovery\n" );
		check( throws( [&]() { writeGeneration( proj, changes( dir ), {} ); }, "Projects/other.proj.recovery" ) &&
			isOld( dir ), "through a pointer: the record itself is named" );
	}

	std::printf( "-- files that are named like temporaries are not POCA's\n" );
	{
		fixture( dir );
		write( a + ".poca-new", "the user's\n" );
		check( run( { "save", dir } ) == 0 && read( a + ".poca-new" ) == "the user's\n", "a save leaves one alone" );
		fixture( dir );
		write( a + ".poca-new", "the user's\n" );
		run( { "save", dir, "replaced", "1" } );
		check( run( { "recover", dir } ) == 0 && read( a + ".poca-new" ) == "the user's\n" &&
			QDir( dir + "/Projects" ).entryList( { "p.proj.poca-new*" }, QDir::Files ).isEmpty(),
			"recovery removes its own temporaries only" );
		fixture( dir );
		QList<Change> c = changes( dir );
		c[0].check = []( const QByteArray& ) { throw Error( "not parsed" ); };
		write( dir + "/Save/b b.save.poca-new", "the user's\n" );
		check( throws( [&]() { writeGeneration( proj, c, {} ); }, "not parsed" ) &&
			read( dir + "/Save/b b.save.poca-new" ) == "the user's\n", "a refused save leaves one alone" );
	}

	std::printf( "-- files that are named like the record's temporaries\n" );
	{
		const QStringList mine = { proj + ".recovery.poca-new", a + ".recovery.poca-new" };
		auto seed = [&]() { fixture( dir ); foreach( const QString& f, mine ) write( f, "the user's\n" ); };
		auto kept = [&]() { return read( mine[0] ) == "the user's\n" && read( mine[1] ) == "the user's\n"; };
		seed();
		check( run( { "save", dir } ) == 0 && isNew( dir ) && kept(), "a save leaves them alone" );
		seed();
		run( { "save", dir, "replaced", "2" } );
		check( run( { "recover", dir } ) == 0 && isOld( dir ) && kept(), "so does a crash and its recovery" );
		// the names POCA itself would take first
		fixture( dir );
		const QString pid = QString::number( QCoreApplication::applicationPid() );
		const QStringList taken = { proj + ".recovery.poca-new-" + pid + "-0",
			a + ".recovery.poca-new-" + pid + "-0", a + ".poca-new-" + pid + "-0" };
		foreach( const QString& f, taken )
			write( f, "the user's\n" );
		QList<Lock::Ref> mineLocks;
		foreach( const QString& f, files( dir ) )
			mineLocks << Lock::acquire( f );
		writeGeneration( proj, changes( dir ), {} );
		check( isNew( dir ) && read( taken[0] ) == "the user's\n" && read( taken[1] ) == "the user's\n" &&
			read( taken[2] ) == "the user's\n", "a name in use is not used" );
	}

	std::printf( "-- recovery of a save that an older POKY left, with hard links\n" );
	{
		deadPoky( dir );
		const QString gen = proj + ".generations/20260101-000000-000-1", b = dir + "/Save/b b.save";
		const QString own = proj + ".generations/20250101-000000-000-2"; // of an earlier POCA save
		write( own + "/0-a.save", "older a\n" );
		check( names( b ) == 3 && names( proj ) == 4, "the files have more names" );
		check( run( { "recover", dir } ) == 0 && isOld( dir ) && noMarkers( dir ), "recovered" );
		check( names( a ) == 1 && names( b ) == 1, "no second name is left of the save's making" );
		check( !QFileInfo::exists( gen ), "POKY's generation is gone" );
		check( read( own + "/0-a.save" ) == "older a\n", "POCA's generation stays" );
		check( names( proj ) == 2 && read( dir + "/user's link" ) == "old proj\n", "the user's link stays" );
		QList<Lock::Ref> mine;
		foreach( const QString& f, files( dir ) )
			mine << Lock::acquire( f );
		check( throws( [&]() { writeGeneration( proj, changes( dir ), {} ); }, "hard link" ) && isOld( dir ),
			"and is still protected" );
		QFile::remove( dir + "/user's link" );
		check( !throws( [&]() { writeGeneration( proj, changes( dir ), {} ); }, "" ) && isNew( dir ),
			"without it the project is saved" );
	}

	std::printf( "-- recovery\n" );
	fixture( dir );
	run( { "save", dir, "replaced", "2" } );
	check( throws( [&]() {
		const Lock::Ref l = Lock::acquire( proj );
		writeGeneration( proj, changes( dir ), {} ); }, "interrupted save" ), "no save over an interrupted one" );
	{
		// opened through another project that shares b: the pointer leads there
		check( run( { "recover", dir, "none", "0", dir + "/Save/b b.save" } ) == 0 && isOld( dir ) && noMarkers( dir ),
			"recovered from a shared save file" );
	}
	fixture( dir );
	run( { "save", dir, "replaced", "2" } );
	{
		QProcess holder;
		holder.start( QCoreApplication::applicationFilePath(), { "hold", a } );
		holder.waitForReadyRead();
		QByteArray out;
		check( run( { "recover", dir }, &out ) == 2 && out.contains( "cannot be undone now" ) &&
			read( a ) == "new a\n", "not while a listed file is open elsewhere" );
		holder.closeWriteChannel();
		holder.waitForFinished();
	}
	{
		QByteArray out;
		check( run( { "recover", dir, "restored", "1" } ) == 9 && run( { "recover", dir } ) == 0 && isOld( dir ) &&
			noMarkers( dir ), "a crash during recovery, then recovery again" );
		fixture( dir );
		run( { "save", dir, "replaced", "2" } );
		write( a, "a third program\n" );
		check( run( { "recover", dir }, &out ) == 2 && out.contains( "changed afterwards" ) &&
			read( a ) == "a third program\n" && read( dir + "/Save/b b.save" ) == "new b\n" &&
			QFileInfo::exists( proj + ".recovery" ), "a file written by someone else: nothing is touched" );
		write( proj + ".recovery", "poky-recovery 2\n" );
		check( run( { "recover", dir }, &out ) == 2 && out.contains( "cannot be read" ),
			"a record of another version stops the open" );
	}
	return s_failed ? 1 : 0;
}
