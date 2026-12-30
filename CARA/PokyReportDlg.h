// POCA Copyright (c) 2026, The Regents of The University of Colorado
#ifndef POCA_POKYREPORTDLG_H
#define POCA_POKYREPORTDLG_H

/* This file is part of POCA, under the GNU General Public License version 3. */

#include <QDialog>
#include <QDialogButtonBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

namespace Poky
{
	// A resizable list of messages. With confirm it offers Continue and Cancel,
	// Cancel being the default; otherwise only Close.
	class ReportDlg : public QDialog
	{
	public:
		ReportDlg( QWidget* parent, const QString& title, const QStringList& lines, bool confirm )
			: QDialog( parent )
		{
			setWindowTitle( title );
			setModal( true );
			setSizeGripEnabled( true );
			QVBoxLayout* top = new QVBoxLayout( this );
			QPlainTextEdit* text = new QPlainTextEdit( this );
			text->setReadOnly( true );
			text->setPlainText( lines.join( "\n\n" ) );
			text->setMinimumSize( 200, 80 );
			top->addWidget( text );
			QDialogButtonBox* box = new QDialogButtonBox( this );
			if( confirm )
			{
				box->addButton( "Continue", QDialogButtonBox::AcceptRole )->setAutoDefault( false );
				box->addButton( QDialogButtonBox::Cancel )->setDefault( true );
			}else
				box->addButton( QDialogButtonBox::Close )->setDefault( true );
			connect( box, &QDialogButtonBox::accepted, this, &QDialog::accept );
			connect( box, &QDialogButtonBox::rejected, this, &QDialog::reject );
			top->addWidget( box );
			resize( 640, 420 );
		}
	};
}

#endif
