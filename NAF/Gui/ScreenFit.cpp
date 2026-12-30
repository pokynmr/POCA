// POCA Copyright (c) 2026, The Regents of The University of Colorado
/* This file is part of POCA, under the GNU General Public License version 2
 * or (at your option) any later version. */

#include "ScreenFit.h"
#include <QAbstractButton>
#include <QApplication>
#include <QBoxLayout>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressDialog>
#include <QScreen>
#include <QScrollArea>
#include <QTextStream>
#include <QTimer>
#include <QPointer>
using namespace Gui;

static const int s_frame = 40; // room for the title bar

static QRect available( QWidget* w )
{
	QRect r = w->screen()->availableGeometry();
	const QStringList test = qEnvironmentVariable( "POCA_SCREEN" ).split( 'x' );
	if( test.size() == 2 )
		r.setSize( r.size().boundedTo( QSize( test[0].toInt(), test[1].toInt() ) ) );
	return r;
}

static bool isButtonRow( QLayoutItem* item )
{
	if( qobject_cast<QDialogButtonBox*>( item->widget() ) ||
		qobject_cast<QAbstractButton*>( item->widget() ) )
		return true;
	QLayout* l = item->layout();
	if( l == 0 )
		return false;
	bool found = false;
	for( int i = 0; i < l->count(); i++ )
	{
		QLayoutItem* sub = l->itemAt( i );
		if( sub->spacerItem() )
			continue;
		if( !qobject_cast<QAbstractButton*>( sub->widget() ) &&
			!qobject_cast<QDialogButtonBox*>( sub->widget() ) )
			return false;
		found = true;
	}
	return found;
}

static void makeScrollable( QDialog* dlg )
{
	QLayout* old = dlg->layout();
	if( old == 0 )
		return;

	// Moving widgets to a new parent loses the focus and the tab order
	QPointer<QWidget> focus = dlg->focusWidget();
	QList< QPointer<QWidget> > chain;
	for( QWidget* w = dlg->nextInFocusChain(); w != dlg; w = w->nextInFocusChain() )
		if( dlg->isAncestorOf( w ) && ( w->focusPolicy() & Qt::TabFocus ) )
			chain.append( w );

	// Keep the trailing button rows outside of the scroll area
	QList<QLayoutItem*> buttons;
	QBoxLayout* box = qobject_cast<QBoxLayout*>( old );
	if( box && box->direction() == QBoxLayout::TopToBottom )
		while( box->count() > 1 && isButtonRow( box->itemAt( box->count() - 1 ) ) )
			buttons.prepend( box->takeAt( box->count() - 1 ) );

	QWidget* content = new QWidget;
	content->setLayout( old ); // takes the layout and its widgets away from dlg

	QScrollArea* scroll = new QScrollArea( dlg );
	scroll->setFrameShape( QFrame::NoFrame );
	scroll->setFocusPolicy( Qt::NoFocus );
	scroll->setWidgetResizable( true );
	scroll->setWidget( content );

	QVBoxLayout* top = new QVBoxLayout( dlg );
	top->setContentsMargins( 0, 0, 0, 0 );
	top->addWidget( scroll, 1 );
	if( !buttons.isEmpty() )
	{
		QVBoxLayout* bottom = new QVBoxLayout;
		bottom->setContentsMargins( 10, 4, 10, 10 );
		top->addLayout( bottom );
		foreach( QLayoutItem* item, buttons )
		{
			if( QLayout* l = item->layout() )
			{
				l->setParent( 0 );
				bottom->addLayout( l );
			}else
			{
				bottom->addWidget( item->widget() );
				delete item;
			}
		}
	}

	for( int i = 1; i < chain.size(); i++ )
		if( chain[i-1] && chain[i] )
			QWidget::setTabOrder( chain[i-1], chain[i] );
	if( focus )
		focus->setFocus();
	else if( !chain.isEmpty() && chain.first() )
		chain.first()->setFocus();
}

static void report( QWidget* w )
{
	const QString path = qEnvironmentVariable( "POCA_FIT_LOG" );
	if( path.isEmpty() )
		return;
	QFile f( path );
	if( !f.open( QIODevice::Append ) )
		return;
	const QRect r = available( w );
	const QSize size = w->frameGeometry().size();
	const QSize min = w->minimumSize().isNull() ? w->minimumSizeHint() : w->minimumSize();
	const bool ok = size.width() <= r.width() && size.height() <= r.height() &&
		min.width() <= r.width() && min.height() <= r.height() - s_frame;
	QTextStream( &f ) << ( ok ? "ok" : "FAIL" ) << "\t" << w->metaObject()->className() << "\t"
		<< w->windowTitle() << "\tsize " << size.width() << "x" << size.height()
		<< "\tminimum " << min.width() << "x" << min.height() << "\n";
}

static void fit( QWidget* w )
{
	const QRect r = available( w );
	const QSize limit( r.width(), r.height() - s_frame );
	QSize size = w->size();

	if( QDialog* dlg = qobject_cast<QDialog*>( w ) )
	{
		// these lay themselves out; they are small or already resizable
		if( !qobject_cast<QMessageBox*>( w ) && !qobject_cast<QFileDialog*>( w ) &&
			!qobject_cast<QProgressDialog*>( w ) )
		{
			makeScrollable( dlg );
			dlg->setMinimumSize( 120, 100 );
			dlg->setMaximumSize( QWIDGETSIZE_MAX, QWIDGETSIZE_MAX );
			dlg->setSizeGripEnabled( true );
		}
	}else if( qobject_cast<QMainWindow*>( w ) )
		w->setMinimumSize( 200, 150 );

	bool large = size.width() > limit.width() || size.height() > limit.height();
	if( w->windowState() & ( Qt::WindowMaximized | Qt::WindowFullScreen ) )
	{
		// maximized is within the screen, unless a smaller screen is being simulated
		if( r == w->screen()->availableGeometry() )
			return;
		w->setWindowState( Qt::WindowNoState );
		size = limit;
		large = true; // place it: it will not be maximized any more
	}

	size = size.boundedTo( limit );
	w->resize( size );
	// A window nobody has placed is left to Qt, which centers dialogs on their
	// parent, unless it had to be shrunk. Calling move() would pin it.
	if( !w->testAttribute( Qt::WA_Moved ) && !large )
		return;
	QPoint pos = w->testAttribute( Qt::WA_Moved ) ? w->pos() : r.topLeft();
	pos.setX( qBound( r.left(), pos.x(), qMax( r.left(), r.right() + 1 - size.width() ) ) );
	pos.setY( qBound( r.top(), pos.y(), qMax( r.top(), r.bottom() + 1 - size.height() - s_frame ) ) );
	w->move( pos );
}

void ScreenFit::install()
{
	qApp->installEventFilter( new ScreenFit( qApp ) );
}

bool ScreenFit::eventFilter( QObject* o, QEvent* e )
{
	if( e->type() != QEvent::Show || !o->isWidgetType() )
		return false;
	QWidget* w = static_cast<QWidget*>( o );
	const Qt::WindowType type = w->windowType();
	if( !w->isWindow() || ( type != Qt::Window && type != Qt::Dialog && type != Qt::Sheet && type != Qt::Tool ) )
		return false;
	if( !w->property( "screenFit" ).toBool() )
	{
		w->setProperty( "screenFit", true );
		fit( w );
	}
	QPointer<QWidget> p( w );
	QTimer::singleShot( 500, qApp, [p]() { if( p ) report( p ); } );
	return false;
}
