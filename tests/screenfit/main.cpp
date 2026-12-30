// POCA Copyright (c) 2026, The Regents of The University of Colorado
#include <Gui/ScreenFit.h>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QScrollArea>
#include <QTest>
#include <cstdio>

static int s_failed = 0;
static void check( bool ok, const char* what )
{
	std::printf( "%s %s\n", ok ? "ok  " : "FAIL", what );
	if( !ok )
		s_failed++;
}

static bool visibleIn( QWidget* child, QWidget* window )
{
	const QRect r( child->mapTo( window, QPoint() ), child->size() );
	return child->isVisible() && window->rect().contains( r );
}

// a dialog far larger than the screen, with the button row given by 'addButtons'
static void tooLarge( const char* name, void (*addButtons)( QDialog*, QVBoxLayout* ) )
{
	std::printf( "-- %s\n", name );
	QDialog dlg;
	QVBoxLayout* top = new QVBoxLayout( &dlg );
	QLabel* content = new QLabel( "content", &dlg );
	content->setMinimumSize( 2000, 1500 );
	top->addWidget( content );
	addButtons( &dlg, top );
	dlg.show();
	QTest::qWait( 300 );
	check( dlg.width() <= 1366 && dlg.height() <= 768 - 40, "opens within 1366x768" );
	dlg.resize( 300, 200 );
	QTest::qWait( 300 );
	check( dlg.width() == 300 && dlg.height() == 200, "can be shrunk to 300x200" );
	foreach( QPushButton* b, dlg.findChildren<QPushButton*>() )
		check( visibleIn( b, &dlg ), "button stays visible" );
	QScrollArea* scroll = dlg.findChild<QScrollArea*>();
	check( scroll && scroll->widget()->width() >= 2000, "content is reachable by scrolling" );
}

int main( int argc, char** argv )
{
	qputenv( "POCA_SCREEN", "1366x768" );
	QApplication app( argc, argv );
	Gui::ScreenFit::install();

	tooLarge( "button row layout", []( QDialog* dlg, QVBoxLayout* top ) {
		QHBoxLayout* row = new QHBoxLayout;
		row->addStretch();
		row->addWidget( new QPushButton( "OK", dlg ) );
		row->addWidget( new QPushButton( "Cancel", dlg ) );
		top->addLayout( row );
	} );
	tooLarge( "button box", []( QDialog* dlg, QVBoxLayout* top ) {
		top->addWidget( new QDialogButtonBox( QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dlg ) );
	} );

	std::printf( "-- focus\n" );
	{
		QDialog dlg;
		QVBoxLayout* top = new QVBoxLayout( &dlg );
		QLineEdit* first = new QLineEdit( &dlg );
		QLineEdit* second = new QLineEdit( &dlg );
		top->addWidget( first );
		top->addWidget( second );
		top->addWidget( new QDialogButtonBox( QDialogButtonBox::Ok, &dlg ) );
		second->setFocus();
		dlg.show();
		QTest::qWait( 300 );
		check( dlg.focusWidget() == second, "focus stays where the dialog put it" );
		QTest::keyClick( second, Qt::Key_Backtab );
		check( dlg.focusWidget() == first, "tab order is kept" );
	}

	std::printf( "-- main window\n" );
	QMainWindow main;
	QLabel* central = new QLabel( "central" );
	central->setMinimumSize( 2000, 1500 );
	main.setCentralWidget( central );
	main.showMaximized();
	QTest::qWait( 300 );
	check( main.width() <= 1366 && main.height() <= 768 - 40, "opens within 1366x768" );
	main.resize( 400, 300 );
	QTest::qWait( 300 );
	check( main.width() == 400 && main.height() == 300, "can be shrunk to 400x300" );

	return s_failed ? 1 : 0;
}
