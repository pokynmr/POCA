// POCA Copyright (c) 2026, The Regents of The University of Colorado
// Open POKY Project, Save and Save As POKY Project through the main window.
// Run with app.sh. All data is written by this test.
#include <Root/Application.h>
#include <Root/UndoManager.h>
#include <Spec/Repository.h>
#include <Spec/Project.h>
#include <Spec/SpectrumPeer.h>
#include <Spec/PeakList.h>
#include <Spec/SpinSystem.h>
#include <Spec/SpinLabel.h>
#include <Spec/ObjectBase.h>
#include "AidaApplication.h"
#include "AidaCentral.h"
#include "PokyProject.h"
#include <QAction>
#include <QApplication>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
#include <unistd.h>

static int s_failed = 0;
static void check( bool ok, const char* what )
{
	std::printf( "%s %s\n", ok ? "ok  " : "FAIL", what );
	std::fflush( stdout );
	if( !ok )
		s_failed++;
}
static void pump( int ms = 300 )
{
	QEventLoop loop;
	QTimer::singleShot( ms, &loop, &QEventLoop::quit );
	loop.exec();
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
	if( f.open( QIODevice::WriteOnly ) )
		f.write( data );
}

// a 16x16 15N-HSQC in Sparky UCSF format
static QByteArray ucsf()
{
	QByteArray res( 180, 0 );
	res.replace( 0, 8, "UCSF NMR" );
	res[10] = 2; res[11] = 1; res[13] = 2;
	const char* nuc[] = { "15N", "1H" };
	const float freq[] = { 60.8f, 600.0f }, width[] = { 2000.0f, 6000.0f }, center[] = { 118.0f, 8.0f };
	for( int i = 0; i < 2; i++ )
	{
		QByteArray axis( 128, 0 );
		axis.replace( 0, qstrlen( nuc[i] ), nuc[i] );
		QDataStream s( &axis, QIODevice::ReadWrite );
		s.setFloatingPointPrecision( QDataStream::SinglePrecision );
		s.device()->seek( 8 ); s << qint32( 16 );
		s.device()->seek( 16 ); s << qint32( 16 );
		s << freq[i] << width[i] << center[i];
		res += axis;
	}
	QDataStream s( &res, QIODevice::Append );
	s.setFloatingPointPrecision( QDataStream::SinglePrecision );
	for( int i = 0; i < 256; i++ )
		s << ( i == 136 ? 1000.0f : 1.0f );
	return res;
}

static const char* s_proj =
	"<sparky project file>\n<savefiles>\n../Save/hsqc.save\n<end savefiles>\n"
	"<molecule>\nname M\n<condition>\nname c\n<resonances>\n"
	"|A1|N|      118.000     15N\n|A1|HN|       8.000      1H\n"
	"<end resonances>\n<end condition>\n<end molecule>\n";

static const char* s_save =
	"<sparky save file>\n<spectrum>\nname hsqc\nmolecule M\ncondition c\n"
	"pathname ../data/hsqc.ucsf\ndimension 2\nshift 0.000000 0.000000\n<ornament>\n"
	"type peak\nid 1\npos 118.000 8.000\nrs |A1|N| |A1|HN|\n"
	"type peak\nid 2\npos 120.000 9.000\n"
	"<end ornament>\n<end spectrum>\n";

// Answers dialogs while a menu item runs and keeps what they said.
struct Dialogs
{
	QString path;		// for the file dialog
	QStringList texts;	// of the report and message boxes
	bool cancel = false;	// Cancel a confirmation instead of Continue
	bool save = false;	// "Save" instead of "Don't Save" before closing
	QString all() const { return texts.join( "\n" ); }
};

static bool menu( AidaCentral* central, const QString& item, Dialogs& d )
{
	QMainWindow* main = static_cast<QMainWindow*>( central->getQt() );
	QAction* action = 0;
	QList<QAction*> todo = main->menuBar()->actions();
	while( action == 0 && !todo.isEmpty() )
	{
		QAction* a = todo.takeFirst();
		if( QMenu* m = a->menu() )
		{
			QMetaObject::invokeMethod( m, "aboutToShow", Qt::DirectConnection );
			todo += m->actions();
		}else if( a->text().remove( '&' ).section( '\t', 0, 0 ) == item )
			action = a;
	}
	if( action == 0 )
		return false;
	d.texts.clear();
	QTimer timer;
	QObject::connect( &timer, &QTimer::timeout, [&]() {
		QWidget* w = QApplication::activeModalWidget();
		if( w == 0 || w->property( "answered" ).toBool() )
			return;
		w->setProperty( "answered", true );
		if( QFileDialog* f = qobject_cast<QFileDialog*>( w ) )
		{
			f->setDirectory( QFileInfo( d.path ).path() );
			f->findChild<QLineEdit*>( "fileNameEdit" )->setText( d.path );
			static_cast<QDialog*>( f )->done( d.path.isEmpty() ? QDialog::Rejected : QDialog::Accepted );
		}else if( QMessageBox* box = qobject_cast<QMessageBox*>( w ) )
		{
			d.texts << box->text();
			// "Don't Save" of the question before closing, else the default
			foreach( QPushButton* b, box->findChildren<QPushButton*>() )
				if( b->text().remove( '&' ) == ( d.save ? "Save" : "Don't Save" ) )
				{
					b->click();
					return;
				}
			box->done( 0 );
		}else
		{
			if( QPlainTextEdit* t = w->findChild<QPlainTextEdit*>() )
				d.texts << t->toPlainText();
			QPushButton* go = 0;
			foreach( QPushButton* b, w->findChildren<QPushButton*>() )
				if( !d.cancel && b->text().remove( '&' ) == "Continue" )
					go = b;
			if( go )
				go->click();
			else
				static_cast<QDialog*>( w )->reject();
		}
	} );
	timer.start( 100 );
	action->trigger();
	pump( 800 );
	return true;
}

static Spec::Project* project( AidaApplication* app )
{
	return app->getRep()->findProject( "M c" );
}
static Spec::PeakList* peaks( AidaApplication* app )
{
	return project( app )->getPeakLists().begin()->second;
}
static void move( AidaApplication* app, Root::Index id, double n, double h )
{
	Spec::PeakList* pl = peaks( app );
	Spec::PeakPos p;
	p[0] = n; p[1] = h;
	pl->setPos( pl->getPeak( id ), p, project( app )->getSpectra().begin()->second );
}

// A project of its own folder; returns the path of the .proj.
static QString fixture( const QString& dir )
{
	write( dir + "/data/hsqc.ucsf", ucsf() );
	write( dir + "/Save/hsqc.save", s_save );
	write( dir + "/Projects/p.proj", s_proj );
	return dir + "/Projects/p.proj";
}

// The same project as POKY 0.1 writes it, with lines POCA does not know.
static QString current( const QString& dir )
{
	const QString proj = fixture( dir );
	const QByteArray head = "file by poky!>\n<version 0.1>\n";
	write( proj, QByteArray( s_proj ).replace( "<sparky project file>\n", "<sparky project " + head )
		+ "pocaUnknown of the project\n" );
	write( dir + "/Save/hsqc.save", QByteArray( s_save ).replace( "<sparky save file>\n", "<sparky save " + head )
		.replace( "<end spectrum>", "pocaUnknown of the save file\n<end spectrum>" ) );
	return proj;
}
// a 16x16x16 3D (15N, 13C, 1H)
static QByteArray ucsf3()
{
	QByteArray res( 180, 0 );
	res.replace( 0, 8, "UCSF NMR" );
	res[10] = 3; res[11] = 1; res[13] = 2;
	const char* nuc[] = { "15N", "13C", "1H" };
	const float freq[] = { 60.8f, 150.9f, 600.0f }, width[] = { 2000.0f, 4500.0f, 6000.0f },
		center[] = { 118.0f, 55.0f, 8.0f };
	for( int i = 0; i < 3; i++ )
	{
		QByteArray axis( 128, 0 );
		axis.replace( 0, qstrlen( nuc[i] ), nuc[i] );
		QDataStream s( &axis, QIODevice::ReadWrite );
		s.setFloatingPointPrecision( QDataStream::SinglePrecision );
		s.device()->seek( 8 ); s << qint32( 16 );
		s.device()->seek( 16 ); s << qint32( 16 );
		s << freq[i] << width[i] << center[i];
		res += axis;
	}
	QDataStream s( &res, QIODevice::Append );
	s.setFloatingPointPrecision( QDataStream::SinglePrecision );
	for( int i = 0; i < 4096; i++ )
		s << ( i == 2184 ? 1000.0f : 1.0f );
	return res;
}

// A peak of the 3D fixture with its label, laid out as POKY 0.1 writes them.
static QByteArray peak3( const char* id, const char* pos, const char* rs, const char* label, const char* xy )
{
	return QByteArray( "type peak\ncolor 0 2 0 white\nflags 0 0 0 0\nid " ) + id + "\npos " + pos + "\nrs " + rs +
		"\n[\ntype label\ncolor 2 0 0 white\nflags 0 0 0 1\nmode 2\npos " + pos + "\nlabel " + label +
		"\nxy " + xy + "\n]\n";
}

static QString fixture3( const QString& dir )
{
	write( dir + "/data/hnca.ucsf", ucsf3() );
	write( dir + "/Save/hnca.save",
		"<sparky save file by poky!>\n<version 0.1>\n<spectrum>\nname hnca\nmolecule M\ncondition c\n"
		"pathname ../data/hnca.ucsf\ndimension 3\nshift 0.000 0.000 0.000\n<ornament>\n" +
		peak3( "1", "118.000 55.000 8.000", "|A2|N| |A2|CA| |A2|HN|", "A2N-CA-HN",
			"118.000,50.066 118.000,6.766 55.000,105.664 55.000,6.766 8.000,105.664 8.000,50.066" ) +
		peak3( "2", "121.000 58.000 8.500", "|A2|N| |G1|CA| |A2|HN|", "A2N-G1CA-A2HN",
			"121.000,58.000 121.000,8.500 58.000,121.000 58.000,8.500 8.500,121.000 8.500,58.000" ) +
		"type peak\ncolor 0 2 0 white\nflags 0 0 0 0\nid 3\npos 115.000 50.000 7.500\n"
		"<end ornament>\n<end spectrum>\n" );
	write( dir + "/Projects/p.proj",
		"<sparky project file by poky!>\n<version 0.1>\n<savefiles>\n../Save/hnca.save\n<end savefiles>\n"
		"<molecule>\nname M\n<condition>\nname c\n<resonances>\n"
		"|A2|N|     119.500     15N\n|A2|CA|     55.000     13C\n|G1|CA|     58.000     13C\n|A2|HN|      8.250     1H\n"
		"<end resonances>\n<end condition>\n<end molecule>\n" );
	return dir + "/Projects/p.proj";
}
static bool yes( void*, const QString&, const QStringList& ) { return true; }

// Saves in place; the message of a refusal, else empty.
static QString inPlace( Poky::Session* s )
{
	QStringList notes;
	try
	{
		s->saveInPlace( notes, yes, 0 );
	}catch( Poky::Error& e )
	{
		return e.msg();
	}
	return QString();
}

static const char* s_step = 0;
static int s_count = 0;
static void dieAt( const char* step )
{
	if( qstrcmp( step, s_step ) == 0 && --s_count == 0 )
		_exit( 9 );
}

// A second process: "crash <proj> <step> <n>" dies during a save, "open <proj>"
// reports whether it could open the project for writing.
static int child( AidaApplication* app, const QStringList& args )
{
	QStringList notes;
	if( args[1] == "hold" ) // another program with the file open
	{
		const Poky::Lock::Ref lock = Poky::Lock::acquire( args[2] );
		std::printf( lock ? "held\n" : "refused\n" );
		std::fflush( stdout );
		std::getchar();
		_exit( 0 );
	}
	try
	{
		QScopedPointer<Poky::Session> s( Poky::Session::open( app, args[2], notes, yes, 0 ) );
		if( args[1] == "open" )
		{
			std::printf( "%s\n", s->readOnlyReason().toUtf8().constData() );
			std::fflush( stdout );
			_exit( s->readOnlyReason().isEmpty() ? 0 : 3 );
		}
		move( app, 1, 119, 8.5 );
		static QByteArray at;
		at = args[3].toLatin1();
		s_step = at.constData();
		s_count = args[4].toInt();
		Poky::g_writeStep = dieAt;
		inPlace( s.data() );
	}catch( Poky::Error& e )
	{
		std::printf( "%s\n", e.msg().toUtf8().constData() );
		std::fflush( stdout );
		_exit( 2 );
	}
	_exit( 0 );
}
static int run( const QStringList& args )
{
	QProcess p;
	p.start( QCoreApplication::applicationFilePath(), args );
	p.waitForFinished( 60000 );
	return p.exitCode();
}

int main( int argc, char** argv )
{
	QApplication::setAttribute( Qt::AA_DontUseNativeDialogs );
	Root::Application qapp( argc, argv );
	AidaApplication* app = new AidaApplication();
	AidaCentral* w = new AidaCentral( new Root::UndoManager( app, 15 ), app );
	pump();
	if( argc > 1 )
		return child( app, qapp.arguments() );

	QTemporaryDir tmp;
	const QString dir = QDir( tmp.path() ).canonicalPath();
	const QString proj = fixture( dir + "/in" );
	write( dir + "/bad.proj", "junk\n" );
	Dialogs d;

	std::printf( "-- a failed second open keeps the session\n" );
	d.path = proj;
	menu( w, "Open POKY Project...", d );
	check( project( app ) != 0, "the project opens" );
	QDir().mkdir( dir + "/first" );
	d.path = dir + "/first";
	menu( w, "Save As POKY Project...", d );
	const QString saved = dir + "/first/Projects/p.proj", work = dir + "/first/Projects/p.poca/work.cara";
	check( QFileInfo::exists( saved ) && QFileInfo::exists( work ), "Save As POKY writes project and sidecar" );
	check( !d.all().contains( "NOT written" ), "nothing is reported as left out of an unchanged project" );
	if( d.all().contains( "NOT written" ) )
		std::printf( "%s\n", d.all().toUtf8().constData() );
	d.path = dir + "/bad.proj";
	menu( w, "Open POKY Project...", d );
	check( d.all().contains( "not a POKY" ), "the other file is refused" );
	move( app, 1, 119, 8.5 );
	const QByteArray before = read( work );
	d.path.clear();
	menu( w, "Save", d );
	check( read( work ) == before && d.all().contains( ".poca" ), "plain Save does not write the sidecar" );
	QDir().mkdir( dir + "/second" );
	d.path = dir + "/second";
	menu( w, "Save As POKY Project...", d );
	check( read( dir + "/second/Save/hsqc.save" ).contains( "pos 119.000 8.500" ),
		"Save As POKY is still available and writes the edit" );

	std::printf( "-- the sidecar opened as a repository\n" );
	app->openRepository( work.toUtf8().constData() );
	app->getRep()->touch();
	d.path.clear();
	menu( w, "Save", d );
	check( read( work ) == before && d.all().contains( "Nothing was saved" ), "plain Save refuses it" );
	d.path = dir + "/first/Projects/p.poca/other.cara";
	menu( w, "Save As...", d );
	check( !QFileInfo::exists( d.path ), "Save As refuses a name in the sidecar" );
	d.path = dir + "/outside.cara";
	menu( w, "Save As...", d );
	check( QFileInfo::exists( d.path ), "Save As outside the sidecar works" );
	app->getRep()->saveToFile( work.toUtf8().constData() ); // leave a clean repository

	std::printf( "-- what the POKY files do not get is said before saving\n" );
	app->newRepository();
	d.path = fixture( dir + "/in2" );
	menu( w, "Open POKY Project...", d );
	Spec::Project* pro = project( app );
	Spec::PeakList* pl = peaks( app );
	pl->setColor( pl->getPeak( 1 ), 3 );
	pl->setVol( pl->getPeak( 1 ), 123, pro->getSpectra().begin()->second );
	Spec::Peak::Assig guess = pl->getPeak( 1 )->getAssig();
	pl->addGuess( pl->getPeak( 2 ), guess, 0.5 );
	Spec::SpinBase* sb = pro->getSpins();
	sb->link( sb->getSpin( 1 ), sb->getSpin( 2 ) );
	Spec::SpinSystem* a = sb->addSystem();
	Spec::SpinSystem* b = sb->addSystem();
	sb->link( a, b );
	pro->getSpectra().begin()->second->setName( "renamed" );
	Spec::SpectrumPeer* extra = new Spec::SpectrumPeer(
		pro->getSpectra().begin()->second->getSpectrum() );
	extra->setType( pro->getSpectra().begin()->second->getType() );
	extra->setName( "added" );
	pro->addSpectrum( extra );
	app->getRep()->addProject( new Spec::Project( app->getRep(), "extra" ) );
	const char* words[] = { "added\" added in POCA", "renamed", "project \"extra\"", "peak color", "amplitude or volume",
		"guesses", "spin link", "sequential link" };
	QDir().mkdir( dir + "/third" );
	d.path = dir + "/third";
	d.cancel = true;
	menu( w, "Save As POKY Project...", d );
	for( const char* word : words )
		check( d.all().contains( word ), word );
	check( QDir( dir + "/third" ).isEmpty(), "Cancel writes nothing" );
	d.cancel = false;
	menu( w, "Save As POKY Project...", d );
	check( QFileInfo::exists( dir + "/third/Projects/p.proj" ), "Continue writes" );
	app->newRepository();
	d.path = dir + "/third/Projects/p.proj";
	menu( w, "Open POKY Project...", d );
	QDir().mkdir( dir + "/fourth" );
	d.path = dir + "/fourth";
	menu( w, "Save As POKY Project...", d );
	for( const char* word : words )
		check( d.all().contains( word ), ( std::string( "kept by the sidecar: " ) + word ).c_str() );

	std::printf( "-- new assignments get a label\n" );
	app->newRepository();
	d.path = fixture( dir + "/in3" );
	menu( w, "Open POKY Project...", d );
	pro = project( app );
	pl = peaks( app );
	Spec::Peak::Assig ass = pl->getPeak( 1 )->getAssig();
	pl->setAssig( pl->getPeak( 2 ), ass );
	Spec::Peak::Position at;
	at.d_pos[0] = 121; at.d_pos[1] = 7;
	const Root::Index added = pl->addPosition( at, pro->getSpectra().begin()->second )->getId();
	pl->setAssig( pl->getPeak( added ), ass );
	Poky::createSpin( pro->getSpins(), "A1", "HA", 4.5, Spec::AtomType( Spec::AtomType::H1 ) );
	QDir().mkdir( dir + "/fifth" );
	d.path = dir + "/fifth";
	menu( w, "Save As POKY Project...", d );
	const QByteArray out = read( dir + "/fifth/Save/hsqc.save" );
	check( out.count( "type label" ) == 2 && out.count( "label A1N-HN\n" ) == 2,
		"the newly assigned and the new peak have a label" );
	check( read( dir + "/fifth/Projects/p.proj" ).contains( "|A1|HA|" ), "a resonance without a peak is written" );

	std::printf( "-- a second Save As does not take rounding for a typed shift\n" );
	app->newRepository();
	d.path = fixture( dir + "/in4" );
	menu( w, "Open POKY Project...", d );
	pro = project( app );
	pl = peaks( app );
	ass = pl->getPeak( 1 )->getAssig();
	for( int i = 0; i < 7; i++ )
	{
		at.d_pos[0] = 118;
		at.d_pos[1] = i ? 8.003 : 8.011; // the average, 8.003625, rounds differently as a float
		pl->setAssig( pl->addPosition( at, pro->getSpectra().begin()->second ), ass );
	}
	QDir().mkdir( dir + "/sixth" );
	d.path = dir + "/sixth";
	menu( w, "Save As POKY Project...", d );
	move( app, 1, 118, 8.004 );
	QDir().mkdir( dir + "/seventh" );
	d.path = dir + "/seventh";
	menu( w, "Save As POKY Project...", d );
	check( !d.all().contains( "was set to" ) && QFileInfo::exists( dir + "/seventh/Projects/p.proj" ),
		"no shift is reported as typed" );

	std::printf( "-- a note with line breaks survives a moved peak\n" );
	app->newRepository();
	d.path = fixture( dir + "/in5" );
	const QByteArray note = "note \"x\nheight is low\nsay \"\"hi\"\"\"\n";
	write( dir + "/in5/Save/hsqc.save", QByteArray( s_save ).replace( "id 1\n", note + "id 1\n" ) );
	menu( w, "Open POKY Project...", d );
	check( project( app ) != 0, "the project opens" );
	if( project( app ) != 0 )
	{
		move( app, 1, 119, 8.5 );
		QDir().mkdir( dir + "/eighth" );
		d.path = dir + "/eighth";
		menu( w, "Save As POKY Project...", d );
		const QByteArray moved = read( dir + "/eighth/Save/hsqc.save" );
		check( moved.contains( note ) && moved.contains( "pos 119.000 8.500" ), "the note is written unchanged" );
	}

	std::printf( "-- attributes and Lua records are said to stay out\n" );
	app->newRepository();
	d.path = fixture( dir + "/in6" );
	menu( w, "Open POKY Project...", d );
	pro = project( app );
	pro->setFieldValue( "Remark", Root::Any( "of the project" ) );
	pro->getSpectra().begin()->second->setFieldValue( "Remark", Root::Any( "of the spectrum" ) );
	peaks( app )->setFieldValue( "Remark", Root::Any( "of the list" ) );
	app->getRep()->getBase()->createObject();
	QDir().mkdir( dir + "/ninth" );
	d.path = dir + "/ninth";
	d.cancel = true;
	menu( w, "Save As POKY Project...", d );
	for( const char* word : { "attributes or comments of the project", "attributes or comments of the spectrum",
		"attributes or comments of the peak list", "1 Lua record(s)" } )
		check( d.all().contains( word ), word );
	d.cancel = false;

	std::printf( "-- a sidecar of an older build is named as such\n" );
	const QString old = dir + "/seventh/Projects/p.poca/map.json";
	QJsonObject m = QJsonDocument::fromJson( read( old ) ).object();
	m.remove( "check" );
	write( old, QJsonDocument( m ).toJson() );
	app->newRepository();
	d.path = dir + "/seventh/Projects/p.proj";
	menu( w, "Open POKY Project...", d );
	check( d.all().contains( "older build" ) && !d.all().contains( "by hand" ) && project( app ) == 0,
		"not opened, not called damaged" );

	std::printf( "-- a sidecar changed by hand is refused\n" );
	const QString map = dir + "/fifth/Projects/p.poca/map.json";
	QByteArray json = read( map );
	const int from = json.indexOf( '[', json.indexOf( "\"peaks\"" ) );
	int to = from, depth = 0;
	do
	{
		depth += json[to] == '[' ? 1 : ( json[to] == ']' ? -1 : 0 );
		to++;
	}while( depth > 0 );
	write( map, json.left( from ) + "[]" + json.mid( to ) );
	app->newRepository();
	d.path = dir + "/fifth/Projects/p.proj";
	menu( w, "Open POKY Project...", d );
	check( d.all().contains( "map.json" ) && project( app ) == 0, "emptied peak records: not opened" );
	write( map, json );
	QFile::remove( map );
	menu( w, "Open POKY Project...", d );
	check( d.all().contains( "map.json" ) && project( app ) == 0, "missing map.json: not opened" );

	QStringList notes;
	std::printf( "-- files of Sparky are not updated in place\n" );
	{
		const QString in = fixture( dir + "/sparky" );
		const QByteArray before = read( in );
		app->newRepository();
		QScopedPointer<Poky::Session> s( Poky::Session::open( app, in, notes, yes, 0 ) );
		check( inPlace( s.data() ).contains( "not written by POKY 0.1" ) && read( in ) == before, "refused" );
	}

	std::printf( "-- update in place\n" );
	{
		const QString in = current( dir + "/place" ), save = dir + "/place/Save/hsqc.save";
		const QByteArray save0 = read( save ), proj0 = read( in );
		app->newRepository();
		QScopedPointer<Poky::Session> s( Poky::Session::open( app, in, notes, yes, 0 ) );
		check( s->readOnlyReason().isEmpty(), "opened with all locks" );
		check( run( { "open", in } ) == 3, "a second process is refused the files" );
		move( app, 1, 119, 8.5 );
		const QString temp = dir + "/place/Projects/p.poca/work.cara.poca-tmp";
		QDir().mkpath( QFileInfo( temp ).path() );
		write( temp, "the user's\n" );
		check( inPlace( s.data() ).isEmpty(), "saved" );
		check( read( temp ) == "the user's\n" &&
			QDir( QFileInfo( temp ).path() ).entryList( { "work.cara.poca-tmp*" }, QDir::Files ).size() == 1,
			"a file named like the sidecar's temporary stays, and none is left" );
		check( read( save ).contains( "pos 119.000 8.500" ) && read( save ).contains( "pos 120.000 9.000" ),
			"the peak moved, the other one stayed" );
		check( read( save ).contains( "pocaUnknown of the save file\n" ) &&
			read( in ).contains( "pocaUnknown of the project\n" ), "unknown lines are kept" );
		const QString gens = in + ".generations";
		const QStringList g = QDir( gens ).entryList( QDir::Dirs | QDir::NoDotAndDotDot );
		check( g.size() == 1 && read( gens + "/" + g.value( 0 ) + "/0-hsqc.save" ) == save0, "backup of the save file" );
		check( !QFileInfo::exists( in + ".recovery" ) && !QFileInfo::exists( save + ".recovery" ),
			"no record left" );
		move( app, 1, 119.5, 8.5 );
		check( inPlace( s.data() ).isEmpty() && read( save ).contains( "pos 119.500 8.500" ), "saved a second time" );
		const QByteArray good = read( save );
		write( save, good + "added by another program\n" );
		move( app, 1, 117, 8.5 );
		check( inPlace( s.data() ).contains( "changed on disk" ) &&
			read( save ) == good + "added by another program\n", "a changed file is not written over" );
		write( save, good );
		const QByteArray map = read( dir + "/place/Projects/p.poca/map.json" );
		write( dir + "/place/Projects/p.poca/map.json", map + " " );
		check( inPlace( s.data() ).contains( "changed on disk" ) && read( save ) == good,
			"a changed sidecar is not written over" );
	}
	app->newRepository();
	{
		QScopedPointer<Poky::Session> s( Poky::Session::open( app, dir + "/place/Projects/p.proj", notes, yes, 0 ) );
		check( project( app ) != 0 && peaks( app )->getPeaks().size() == 2, "the updated project opens again" );
	}

	std::printf( "-- the process dies during an update, the next one opens\n" );
	const struct { const char* step; const char* n; } crash[] = { { "temporaries", "1" }, { "record", "1" },
		{ "replaced", "1" }, { "replaced", "2" }, { "replaced", "3" } };
	for( const auto& c : crash )
	{
		const QString in = current( dir + "/crash-" + c.step + c.n );
		const QString save = QFileInfo( in ).path() + "/../Save/hsqc.save";
		const QByteArray save0 = read( save ), proj0 = read( in );
		const int status = run( { "crash", in, c.step, c.n } );
		const bool half = read( save ) != save0;
		app->newRepository();
		QScopedPointer<Poky::Session> s( Poky::Session::open( app, in, notes, yes, 0 ) );
		check( status == 9 && half == ( qstrcmp( c.step, "replaced" ) == 0 ) && read( save ) == save0 &&
			read( in ) == proj0 && !QFileInfo::exists( in + ".recovery" ) &&
			!QFileInfo::exists( QFileInfo( in ).path() + "/p.poca/map.json" ),
			( QByteArray( "crash at " ) + c.step + " " + c.n + ": the earlier files are back" ).constData() );
	}

	std::printf( "-- open in another program\n" );
	{
		const QString in = current( dir + "/held" ), save = dir + "/held/Save/hsqc.save";
		const Poky::Lock::Ref other = Poky::Lock::acquire( save ); // this process plays the other one
		QProcess p; // a second POCA
		p.start( QCoreApplication::applicationFilePath(), { "open", in } );
		p.waitForFinished( 60000 );
		check( p.exitCode() == 3 && p.readAllStandardOutput().contains( "another program" ),
			"opens, with in-place update refused" );
	}

	std::printf( "-- closing the project releases the locks\n" );
	{
		const QString in = current( dir + "/release" );
		app->newRepository();
		d.path = in;
		menu( w, "Open POKY Project...", d );
		check( run( { "open", in } ) == 3, "locked while open in the window" );
		app->newRepository();
		pump();
		check( run( { "open", in } ) == 0, "free after the repository was closed" );
		menu( w, "Open POKY Project...", d );
		QDir().mkdir( dir + "/elsewhere" );
		d.path = dir + "/elsewhere";
		menu( w, "Save As POKY Project...", d );
		check( run( { "open", in } ) == 0 && run( { "open", dir + "/elsewhere/Projects/p.proj" } ) == 3,
			"after Save As the new files are locked, the old ones free" );
	}

	std::printf( "-- Save POKY Project writes over the originals\n" );
	{
		const QString in = current( dir + "/menu" ), save = dir + "/menu/Save/hsqc.save";
		const QByteArray save0 = read( save ), data0 = read( dir + "/menu/data/hsqc.ucsf" );
		app->newRepository();
		d.path = in;
		menu( w, "Open POKY Project...", d );
		move( app, 1, 119, 8.5 );
		d.path.clear();
		check( menu( w, "Save POKY Project", d ) && d.all().contains( "Saved " + in ), "the menu item saves" );
		check( read( save ).contains( "pos 119.000 8.500" ) && !app->getRep()->isDirty(),
			"the original is updated and nothing is left to save" );
		check( read( dir + "/menu/data/hsqc.ucsf" ) == data0, "the spectrum file is not touched" );
		const QStringList g = QDir( in + ".generations" ).entryList( QDir::Dirs | QDir::NoDotAndDotDot );
		check( g.size() == 1 && read( in + ".generations/" + g.value( 0 ) + "/0-hsqc.save" ) == save0,
			"the file from before is kept" );
		const QByteArray good = read( save );
		move( app, 1, 118.5, 8.5 );
		write( save, good + "added by another program\n" );
		menu( w, "Save POKY Project", d );
		check( d.all().contains( "changed on disk" ) && read( save ) == good + "added by another program\n" &&
			app->getRep()->isDirty(), "a changed file is kept, the edit stays unsaved" );
		write( save, good );
		write( save + ".recovery", "poky-recovery 1\n" );
		menu( w, "Save POKY Project", d );
		check( d.all().contains( "move this recovery record somewhere else:\n" + save + ".recovery" ) &&
			read( save ) == good, "a record that appeared since the open is named, nothing is written" );
		QFile::remove( save + ".recovery" );
		app->newRepository();
	}
	{
		const QString in = current( dir + "/menu-held" ), save = dir + "/menu-held/Save/hsqc.save";
		const QByteArray save0 = read( save );
		QProcess holder;
		holder.start( QCoreApplication::applicationFilePath(), { "hold", save } );
		holder.waitForReadyRead( 60000 );
		d.path = in;
		menu( w, "Open POKY Project...", d );
		move( app, 1, 119, 8.5 );
		d.path.clear();
		menu( w, "Save POKY Project", d );
		check( d.all().contains( "another program" ) && read( save ) == save0, "held elsewhere: refused" );
		holder.closeWriteChannel();
		holder.waitForFinished();
		menu( w, "Save POKY Project", d );
		check( d.all().contains( "another program" ) && read( save ) == save0,
			"still refused after it lets go: what was read may be old" );
		app->newRepository();
	}
	{
		const QString in = fixture( dir + "/menu-old" ), save = dir + "/menu-old/Save/hsqc.save";
		const QByteArray save0 = read( save );
		d.path = in;
		menu( w, "Open POKY Project...", d );
		move( app, 1, 119, 8.5 );
		d.path.clear();
		menu( w, "Save POKY Project", d );
		check( d.all().contains( "not written by POKY 0.1" ) && read( save ) == save0, "an older format: refused" );
		app->newRepository();
	}
	if( ::geteuid() != 0 )
	{
		const QString in = current( dir + "/menu-unlockable" ), save = dir + "/menu-unlockable/Save/hsqc.save";
		const QByteArray save0 = read( save );
		write( save + ".lock", QByteArray() );
		QFile::setPermissions( save + ".lock", QFileDevice::Permissions() );
		d.path = in;
		menu( w, "Open POKY Project...", d );
		check( project( app ) != 0 && d.all().contains( "cannot be opened" ), "no lock: opens and says why" );
		move( app, 1, 119, 8.5 );
		d.path.clear();
		menu( w, "Save POKY Project", d );
		check( d.all().contains( "cannot be opened" ) && read( save ) == save0, "no lock: not written over" );
		app->newRepository();
	}

	if( ::geteuid() != 0 )
	{
		std::printf( "-- an interrupted save where the files cannot be locked\n" );
		const QString in = current( dir + "/crash-unlockable" ), save = dir + "/crash-unlockable/Save/hsqc.save";
		const QByteArray save0 = read( save ), proj0 = read( in );
		check( run( { "crash", in, "replaced", "1" } ) == 9 && read( save ) != save0, "a save dies half done" );
		foreach( const QString& file, QStringList() << in << save )
			QFile::setPermissions( file + ".lock", QFileDevice::Permissions() );
		app->newRepository();
		QScopedPointer<Poky::Session> s( Poky::Session::open( app, in, notes, yes, 0 ) );
		check( read( save ) == save0 && read( in ) == proj0 && !QFileInfo::exists( in + ".recovery" ) &&
			!s->readOnlyReason().isEmpty(), "the earlier files are back, and it is read-only" );
	}

	std::printf( "-- a 3D spectrum\n" );
	{
		app->newRepository();
		const QString in = fixture3( dir + "/three" ), save = dir + "/three/Save/hnca.save";
		const QByteArray save0 = read( save ), proj0 = read( in );
		d.path = in;
		menu( w, "Open POKY Project...", d );
		check( project( app ) != 0 && !project( app )->getSpectra().empty() &&
			peaks( app )->getPeaks().size() == 3, "3D: the spectrum and its peaks are shown" );
		d.path.clear();
		menu( w, "Save POKY Project", d );
		check( read( save ) == save0 && read( in ) == proj0, "3D: saving without an edit changes nothing" );

		Spec::PeakList* pl = peaks( app );
		Spec::SpectrumPeer* peer = project( app )->getSpectra().begin()->second;
		Spec::PeakPos p = pl->getPos( pl->getPeak( 1 ), peer );
		p[0] = 119; p[1] = 56; p[2] = 8.25;
		pl->setPos( pl->getPeak( 1 ), p, peer );
		pl->setAssig( pl->getPeak( 3 ), pl->getPeak( 2 )->getAssig() );
		pl->deletePosition( pl->getPeak( 2 ) );
		Spec::Peak::Position at;
		at.d_pos[0] = 116; at.d_pos[1] = 52; at.d_pos[2] = 7.75;
		const Root::Index added = pl->addPosition( at, peer )->getId();
		pl->setAssig( pl->getPeak( added ), pl->getPeak( 1 )->getAssig() );
		menu( w, "Save POKY Project", d );
		const QByteArray out = read( save );
		check( out.contains( "pos 119.000 56.000 8.250" ), "3D: a moved peak" );
		check( out.contains( "xy 119.000,51.066 119.000,7.016 56.000,106.664 56.000,7.016 8.250,106.664 8.250,51.066" ),
			"3D: its label moves with it on every pair of axes" );
		check( !out.contains( "121.000 58.000" ), "3D: a deleted peak and its label" );
		check( out.contains( "pos 115.000 50.000 7.500\nrs |A2|N| |G1|CA| |A2|HN|\n[\ntype label" ) &&
			out.contains( "label A2N-G1CA-A2HN" ), "3D: a first assignment gets a label" );
		check( out.contains( "xy 115.000,50.000 115.000,7.500 50.000,115.000 50.000,7.500 7.500,115.000 7.500,50.000" ),
			"3D: with a place for every pair of axes" );
		check( out.contains( "pos 116.000 52.000 7.750\nrs |A2|N| |A2|CA| |A2|HN|" ), "3D: a new peak" );
		check( read( in ).contains( "|A2|CA|     54 " ) && read( in ).contains( "|G1|CA|     50 " ),
			"3D: resonances are the averages" );
		app->newRepository();
		d.path = in;
		menu( w, "Open POKY Project...", d );
		check( project( app ) != 0 && peaks( app )->getPeaks().size() == 3, "3D: opens again with the sidecar" );
		d.path.clear();
		menu( w, "Save POKY Project", d );
		check( read( save ) == out, "3D: and saves the same file" );
		app->newRepository();
	}

	std::printf( "-- Export to POKY from the File menu\n" );
	{
		app->newRepository();
		d.path = fixture( dir + "/in-export" );
		menu( w, "Open POKY Project...", d );
		d.path.clear();
		check( menu( w, "Export to POKY...", d ) && d.texts.isEmpty(), "cancelling the folder name does nothing" );
		d.path = dir + "/package";
		menu( w, "Export to POKY...", d );
		check( QFileInfo::exists( d.path + "/return.tsv" ), "a package is written" );
		check( d.all().contains( "File > Import" ) && d.all().contains( "/package/return.tsv" ),
			"the message says how to open it in POKY" );
		menu( w, "Export to POKY...", d );
		check( d.all().contains( "already holds an export" ), "a failure is shown, not only logged" );
		app->newRepository();
	}

	std::printf( "-- how POKY starts POCA: a .proj to open, then close and save\n" );
	{
		app->newRepository();
		const QString in = current( dir + "/from-poky" ), save = dir + "/from-poky/Save/hsqc.save";
		d.texts.clear();
		w->openPoky( in );
		check( project( app ) != 0 && !app->getRep()->isDirty(), "it opens with nothing to save" );
		move( app, 1, 119, 8.5 );
		d.save = true;
		d.path = fixture( dir + "/next" );
		menu( w, "Open POKY Project...", d );
		check( d.all().contains( "save the changes to the POKY project" ) &&
			read( save ).contains( "pos 119.000 8.500" ), "leaving it saves into the POKY files" );
		d.save = false;
		app->newRepository();
	}

	std::fflush( stdout );
	_exit( s_failed ? 1 : 0 ); // no orderly shutdown, the test is over
}
