// POCA Copyright (c) 2026, The Regents of The University of Colorado
// Accented paths and names through the main window. Run with gui.sh.
#include <Root/Application.h>
#include <Root/SymbolString.h>
#include <Root/UndoManager.h>
#include <Spec/Repository.h>
#include <Spec/Project.h>
#include <Spec/SpectrumPeer.h>
#include <Spec/SpinLabel.h>
#include <Spec/Spectrum.h>
#include <Spec/Factory.h>
#include <SpecView/DynValueEditor.h>
#include <Qt3Compat.h>
#include "AidaApplication.h"
#include "AidaCentral.h"
#include <QAction>
#include <QApplication>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeView>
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

// an 8x8 two dimensional NMRPipe file with every point at 'value'
static QByteArray pipe2d( float value )
{
	float h[512] = { 0 };
	const int field[] = { 2, 9, 24, 25, 99, 219, 106, 56, 55, 100, 119, 101, 229, 218, 249 };
	const float set[] = { 2.345f, 2, 2, 1, 8, 8, 1, 1, 1, 2400, 600, 3600, 1824, 60.8f, 6262.4f };
	for( int i = 0; i < 15; i++ )
		h[ field[i] ] = set[i];
	QByteArray res( reinterpret_cast<const char*>( h ), sizeof( h ) );
	res.replace( 16 * 4, 2, "1H" );
	res.replace( 18 * 4, 3, "15N" );
	for( int i = 0; i < 64; i++ )
		res.append( reinterpret_cast<const char*>( &value ), 4 );
	return res;
}

// parameters of one dimension of an 8x8 Bruker spectrum, first point at 'offset' ppm
static QByteArray procs( float offset )
{
	return "##$SI= 8\n##$XDIM= 8\n##$OFFSET= " + QByteArray::number( offset ) +
		"\n##$SW_p= 2400\n##$SF= 600\n##$MC2= 0\n##$YMAX_p= 1\n##$YMIN_p= 0\n"
		"##$BYTORDP= 0\n##$NC_proc= 0\n";
}

// the first and last point of one axis
static bool range( const Spec::Spectrum* s, int dim, double first, double last )
{
	const Spec::Scale& scale = s->getScale( dim );
	const double a = scale.getFreq( 0 ), b = scale.getFreq( scale.getSampleCount() - 1 );
	if( qAbs( a - first ) < 1e-4 && qAbs( b - last ) < 1e-4 )
		return true;
	std::printf( "     axis %d: %.5f to %.5f, expected %.5f to %.5f\n", dim, a, b, first, last );
	return false;
}

static QByteArray repository( const QString& spectrum )
{
	return QStringLiteral(
		"<?xml version='1.0' encoding='ISO-8859-1'?>\n"
		"<repository version='1' sub='13' creator='CARA 1.9' modified='x' author=''>\n"
		"<odef class='Project'>\n<fld name='Note' type='String' desc=''/>\n</odef>\n"
		"<library nterm='' cterm='' gensys=''>\n"
		"<spectrum-type name='HSQC'>\n<dim name='N' atom='N15' width='0.5'/>\n"
		"<dim name='H' atom='H1' width='0.05'/>\n</spectrum-type>\n</library>\n"
		"<project name='Proj\u00e9' next='2' swf='1.0' x='0' y='0' z='0'>\n"
		"<fld name='Note' type='String'>one-line \u00e9 \u00b5 \u00c5</fld>\n"
		"<sequence >\n</sequence>\n"
		"<spectrum type='HSQC' id='1' name='Sp\u00e9' path='%1' relPath='hsqc.ucsf'>\n"
		"<level pmax='1000' pnoise='10' nmax='-10' nnoise='-10' thres='100' factor='1.4'/>\n"
		"</spectrum>\n<spinbase>\n</spinbase>\n</project>\n<database>\n</database>\n</repository>\n" )
		.arg( spectrum ).toLatin1();
}

// Triggers a menu item of the main window and answers its file dialog
static bool menu( QWidget* main, const QString& item, const QString& file )
{
	// the File menu, through the menu bar
	QAction* action = 0;
	QList<QAction*> todo = static_cast<QMainWindow*>( main )->menuBar()->actions();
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
	{
		std::printf( "no menu item %s\n", item.toUtf8().constData() );
		return false;
	}
	bool answered = false;
	QTimer timer;
	QObject::connect( &timer, &QTimer::timeout, [&]() {
		QWidget* w = QApplication::activeModalWidget();
		if( QFileDialog* dlg = qobject_cast<QFileDialog*>( w ) )
		{
			dlg->setDirectory( QFileInfo( file ).path() );
			dlg->findChild<QLineEdit*>( "fileNameEdit" )->setText( QFileInfo( file ).fileName() );
			answered = true;
				static_cast<QDialog*>( dlg )->done( QDialog::Accepted );
		}else if( QMessageBox* box = qobject_cast<QMessageBox*>( w ) )
		{
			std::printf( "message: %s\n", box->text().toUtf8().constData() );
			box->done( 1 ); // Cancel, or OK of an alert
		}
	} );
	timer.start( 200 );
	action->trigger();
	pump( 800 );
	return answered;
}

// selects parent/name in the project tree
static bool select( QWidget* main, const QString& parent, const QString& name )
{
	foreach( QTreeView* tree, main->findChildren<QTreeView*>() )
	{
		QAbstractItemModel* m = tree->model();
		if( m == 0 || m->rowCount() == 0 )
			continue;
		foreach( const QModelIndex& i, m->match( m->index( 0, 0 ), Qt::DisplayRole, name, -1,
			Qt::MatchExactly | Qt::MatchRecursive | Qt::MatchWrap ) )
			if( i.parent().data().toString().startsWith( parent ) )
			{
				tree->setCurrentIndex( i );
				pump( 200 );
				return true;
			}
	}
	return false;
}

int main( int argc, char** argv )
{
	QApplication::setAttribute( Qt::AA_DontUseNativeDialogs );
	Root::Application app( argc, argv );
	AidaApplication* aida = new AidaApplication();
	AidaCentral* central = new AidaCentral( new Root::UndoManager( aida, 15 ), aida );
	QWidget* main = central->getQt();
	pump();

	QTemporaryDir tmp;
	const QString dir = QDir( tmp.path() ).canonicalPath() + QStringLiteral( "/donn\u00e9es" );
	QDir().mkpath( dir );
	const QString spectrum = dir + "/hsqc.ucsf";
	const QString project = dir + "/proj.cara";
	write( spectrum, ucsf() );
	write( project, repository( spectrum ) );
	const QByteArray latinPath = "path='" + spectrum.toLatin1() + "'";

	std::printf( "-- open and save under an accented path\n" );
	check( menu( main, "Open...", project ), "Open dialog answered" );
	Spec::Repository* rep = aida->getRep();
	check( rep->getProjects().size() == 1, "repository opened" );
	if( rep->getProjects().empty() )
	{
		// the other sections can still run from a plain path
		const QString plain = tmp.path() + "/plain.cara";
		write( tmp.path() + "/hsqc.ucsf", ucsf() );
		write( plain, repository( tmp.path() + "/hsqc.ucsf" ) );
		menu( main, "Open...", plain );
		rep = aida->getRep();
		if( rep->getProjects().empty() )
			return 1;
	}
	Spec::Project* pro = rep->getProjects().begin()->second;
	Spec::SpectrumPeer* peer = pro->getSpectra().begin()->second;
	check( peer->getSpectrum() && peer->getSpectrum()->getDimCount() == 2 &&
		QString::fromUtf8( peer->getFilePath() ) == spectrum, "spectrum opened from its accented path" );

	const QString first = dir + QStringLiteral( "/\u00e9.cara" );
	const QString second = dir + QStringLiteral( "/\u00fc.cara" );
	menu( main, "Save As...", first );
	const QByteArray saved = read( first );
	check( !saved.isEmpty(), "Save As wrote the chosen name" );
	check( saved.contains( latinPath ), "spectrum path kept, in ISO-8859-1" );
	check( saved.contains( "atom='N15'" ) && !saved.contains( "atom='?'" ), "calibration is not the dummy's" );
	menu( main, "Save As...", second );
	check( !read( second ).isEmpty() && read( first ) == saved, "a second name does not overwrite the first" );

	std::printf( "-- attribute editor, opened and closed without typing\n" );
	bool edited = false;
	QTimer::singleShot( 500, [&edited]() {
		QWidget* dlg = QApplication::activeModalWidget();
		if( dlg == 0 )
			return;
		foreach( QTableWidget* t, dlg->findChildren<QTableWidget*>() )
			for( int r = 0; r < t->rowCount(); r++ )
				for( int c = 0; c < t->columnCount(); c++ )
					if( t->item( r, c ) && t->item( r, c )->text().startsWith( "one-line" ) )
					{
						t->setFocus();
						t->editItem( t->item( r, c ) );
						pump( 200 );
						edited = true;
					}
		if( QPushButton* b = dlg->findChild<QPushButton*>() )
		{
			b->setFocus();
			pump( 200 );
			b->click();
		}
	} );
	Spec::DynValueEditor::edit( main, rep->findObjectDef( Spec::Repository::keyProject ), pro );
	pump();
	check( edited, "editor was opened on the attribute" );
	menu( main, "Save As...", tmp.path() + "/edited.cara" );
	check( read( tmp.path() + "/edited.cara" ).contains(
		QStringLiteral( ">one-line \u00e9 \u00b5 \u00c5</fld>" ).toLatin1() ), "accented attribute unchanged" );

	std::printf( "-- project tree of an accented project\n" );
	const QString name = "Proj"; // prefix of the accented name
	foreach( const QString& node, QStringList() << "Spectra" << "Peak Lists" << "Samples" << "Sequence"
		<< "Spins" << "Systems" << "Spin Links" )
	{
		check( select( main, name, node ), ( "selected " + node ).toUtf8().constData() );
	}

	std::printf( "-- spin labels\n" );
	check( Spec::SpinLabel::parse( "CA" ).format() == "CA", "spin label carries no padding" );

	// the print preview sizes its page after adding it, before the window shows
	std::printf( "-- scroll view content sized later\n" );
	{
		Q3ScrollView view;
		QWidget* page = new QWidget;
		view.addChild( page );
		page->setFixedSize( 600, 800 );
		view.show();
		pump();
		check( view.contentsWidth() == 600 && view.contentsHeight() == 800, "content follows the page size" );
	}

	std::printf( "-- NMRPipe 2D\n" );
	{
		const QString path = tmp.path() + "/plane.ft2";
		write( path, pipe2d( 1000.0f ) );
		Root::Ref<Spec::Spectrum> s = Spec::Factory::createSpectrum( path.toUtf8().constData() );
		s->open();
		check( s->getAt( Root::Point( 3, 3 ) ) == 1000.0f, "a positive point stays positive" );
	}

	// point i of an axis: UCSF as Sparky and POKY count it, center + width/2 - i*width/size;
	// NMRPipe (ORIG + width*(size-1-i)/size)/frequency; Bruker OFFSET - i*width/size
	std::printf( "-- point positions\n" );
	{
		write( tmp.path() + "/axes.ucsf", ucsf() );
		Root::Ref<Spec::Spectrum> u = Spec::Factory::createSpectrum( ( tmp.path() + "/axes.ucsf" ).toUtf8().constData() );
		const double n = 2000.0 / 60.8f, h = 6000.0 / 600.0;
		check( range( u, 0, 118 + n / 2, 118 - n / 2 + n / 16 ) &&
			range( u, 1, 8 + h / 2, 8 - h / 2 + h / 16 ), "UCSF follows the Sparky convention" );

		write( tmp.path() + "/axes.ft2", pipe2d( 1.0f ) );
		Root::Ref<Spec::Spectrum> p = Spec::Factory::createSpectrum( ( tmp.path() + "/axes.ft2" ).toUtf8().constData() );
		check( range( p, 0, ( 3600 + 2400 * 7 / 8.0 ) / 600, 3600 / 600.0 ) &&
			range( p, 1, ( 6262.4f + 1824 * 7 / 8.0 ) / 60.8f, 6262.4f / 60.8f ), "NMRPipe counts from ORIG" );

		QDir( tmp.path() ).mkdir( "bruker" );
		write( tmp.path() + "/bruker/procs", procs( 10 ) );
		write( tmp.path() + "/bruker/proc2s", procs( 12 ) );
		write( tmp.path() + "/bruker/2rr", QByteArray( 256, 0 ) );
		Root::Ref<Spec::Spectrum> b = Spec::Factory::createSpectrum( ( tmp.path() + "/bruker/2rr" ).toUtf8().constData() );
		check( range( b, 0, 10, 10 - 4 * 7 / 8.0 ) && range( b, 1, 12, 12 - 4 * 7 / 8.0 ),
			"Bruker counts from OFFSET" );
	}

	std::printf( "-- names\n" );
	const QString accented = QStringLiteral( "B\u00e9r\u00e9nice" );
	check( QString::fromUtf8( Root::SymbolString( accented ).data() ) == accented, "a QString name is not cut" );

	std::fflush( stdout );
	_exit( s_failed ? 1 : 0 ); // no orderly shutdown, the test is over
}
