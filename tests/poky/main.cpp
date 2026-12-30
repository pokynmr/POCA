// POCA Copyright (c) 2026, The Regents of The University of Colorado
/* This file is part of POCA, under the GNU General Public License version 3. */

#include <PokyFile.h>
#include <PokyReportDlg.h>
#include <Gui/ScreenFit.h>
#include <QApplication>
#include <QTest>
#include <cstdio>

static int s_failed = 0;
static void check( bool ok, const char* what )
{
	std::printf( "%s %s\n", ok ? "ok  " : "FAIL", what );
	if( !ok )
		s_failed++;
}

// written for this test from the facts in docs/poky-format.md
static const char* s_save =
	"<sparky save file>\n"
	"<version 0.1>\n"
	"<spectrum>\n"
	"name synthetic\n"
	"molecule M\n"
	"condition c\n"
	"pathname ../data/synthetic.ucsf\n"
	"dimension 2\n"
	"shift 0.000000 0.000000\n"
	"<view>\n"
	"name kept as it is   \n"
	"<end view>\n"
	"<ornament>\n"
	"type peak\n"
	"color 1 2 3\n"
	"id 1\n"
	"pos 4.000 8.000\n"
	"height 10 20\n"
	"rs |A1|HA| |?|?|\n"
	"[\n"
	"type label\n"
	"label A1HA-?\n"
	"pos 4.000 8.000\n"
	"xy 1,2 3,4\n"
	"]\n"
	"type peak\n"
	"id 2\n"
	"pos 3.000 7.000\n"
	"surprise 1\n"
	"<end ornament>\n"
	"<end spectrum>\n";

static const char* s_proj =
	"<sparky project file>\n"
	"<savefiles>\n"
	"../Save/synthetic.save\n"
	"<end savefiles>\n"
	"<molecule>\n"
	"name M\n"
	"<condition>\n"
	"name c\n"
	"<resonances>\n"
	"|A1|HA|      4.000         1H\n"
	"<end resonances>\n"
	"<end condition>\n"
	"<end molecule>\n";

static bool rejects( const QByteArray& data )
{
	try
	{
		Poky::SaveFile f;
		f.parse( data );
	}catch( Poky::Error& )
	{
		return true;
	}
	return false;
}

static bool rejectsProj( const QByteArray& data )
{
	try
	{
		Poky::ProjFile f;
		f.parse( data );
	}catch( Poky::Error& )
	{
		return true;
	}
	return false;
}

static void damaged()
{
	std::printf( "-- damaged input\n" );
	const QByteArray save( s_save ), proj( s_proj );
	check( rejectsProj( proj.left( proj.indexOf( "<end resonances>" ) ) ), "a project cut inside the resonances" );
	check( rejectsProj( proj.left( proj.indexOf( "<end condition>" ) ) ), "a project cut after the resonances" );
	check( rejectsProj( proj.left( proj.indexOf( "<end molecule>" ) + 5 ) ), "a project cut inside a marker" );
	foreach( const char* bad, QList<const char*>() << "nan" << "inf" << "-inf" )
	{
		check( rejectsProj( QByteArray( proj ).replace( "4.000         1H", QByteArray( bad ) + " 1H" ) ),
			"a resonance that is not a number" );
		check( rejects( QByteArray( save ).replace( "pos 4.000 8.000\nheight", QByteArray( "pos 4.000 " ) + bad + "\nheight" ) ),
			"a position that is not finite" );
		check( rejects( QByteArray( save ).replace( "shift 0.000000 0.000000", QByteArray( "shift 0 " ) + bad ) ),
			"a shift that is not finite" );
		check( rejects( QByteArray( save ).replace( "xy 1,2 3,4", QByteArray( "xy 1,2 3," ) + bad ) ),
			"a label place that is not finite" );
	}
	foreach( const char* line, QList<const char*>() << "pos 4.000 8.000\nheight" << "rs |A1|HA| |?|?|" << "id 1\n" )
	{
		QByteArray twice( line );
		const int nl = twice.indexOf( '\n' );
		const QByteArray first = nl < 0 ? twice : twice.left( nl );
		check( rejects( QByteArray( save ).replace( line, first + "\n" + line ) ), "a line given twice in a peak" );
	}
	check( rejects( QByteArray( save ).replace( "label A1HA-?\n", "label A1HA-?\n]\nrs |?|?| |?|?|\n[\n" ) ),
		"an assignment after the nested objects" );
	check( rejects( QByteArray( save ).replace( "shift 0.000000 0.000000\n", "shift 0 0\nshift 0 0\n" ) ),
		"a second shift of the spectrum" );
}

static void files( const QByteArray& save, const char* eol )
{
	std::printf( "-- files, %s\n", eol[0] == '\r' ? "CRLF" : "LF" );
	Poky::SaveFile f;
	f.parse( save );
	check( f.text.render() == save, "an unchanged file is written byte for byte" );
	check( f.dim == 2 && f.name == "synthetic" && f.peaks.size() == 2, "header and peaks are read" );
	const Poky::Peak p = f.peaks[0];
	check( p.id == 1 && p.pos == QVector<double>( { 4.0, 8.0 } ) && p.rs[0].assigned() &&
		!p.rs[1].assigned(), "position and assignment are read" );
	check( p.fitLines.size() == 1 && p.labels.size() == 1 && p.unknown.isEmpty(),
		"fit lines and the label belong to the peak" );
	check( Poky::autoLabel( p.rs ) == "A1HA-?", "generated label" );
	check( f.peaks[1].unknown == "surprise 1", "an unknown attribute is reported" );

	QByteArray expected = save;
	expected.replace( "rs |A1|HA| |?|?|", "rs |A1|HA| |A1|HN|" );
	f.text.replace( p.rsLine, Poky::rsLine( { p.rs[0], Poky::Assign( "A1", "HN" ) } ) );
	check( f.text.render() == expected, "replacing a line changes that line only" );

	const QByteArray added = QByteArray( "type peak" ) + eol;
	f.text.insertBefore( f.ornamentEnd, "type peak" );
	expected.replace( "<end ornament>", added + "<end ornament>" );
	check( f.text.render() == expected, "an added line has the line end of the file" );

	const int height = p.fitLines[0];
	expected.replace( QByteArray( "height 10 20" ) + eol, "" );
	f.text.remove( height );
	check( f.text.render() == expected, "a removed line takes its line end with it" );
}

// Notes with line breaks as POKY writes them: the lines of the note as they are
// inside one pair of quotes, quotes doubled. The first nine were written by POKY;
// the others follow the same form. Second lines start with every word the parser
// knows.
static const char* s_notes[] = {
	"overlaps with Q4\nsecond line",
	"weak\n<10% of expected intensity",
	"check\n<check again>",
	"two options\npos 2 is better",
	"x\nrs ambiguous",
	"x\ntype of overlap unclear",
	"x\nheight is low",
	"see\n[",
	"x\nsay \"\"hi\"\"",
	"x\nintegral is off",
	"x\nlinewidth is broad",
	"x\ngd fit failed",
	"x\nfq aliased?",
	"x\nid unsure",
	"x\ncolor is odd",
	"x\nnote \"\"h\"\"",
	"see\n]",
	"x\n<spectrum>",
	"x\n<ornament>",
	"x\n<end ornament>",
	"x\n<end spectrum>",
	"say \"\"hi\"\"\nagain",
	"\"\"\nquoted first",
	"x\n",
	"\ny",
	"x\nheight 1 2\n\npos 1 2\nlast \"\"",
};

static void notes()
{
	std::printf( "-- notes with line breaks\n" );
	foreach( const char* eol, QList<const char*>() << "\n" << "\r\n" )
		for( const char* note : s_notes )
		{
			const QByteArray plain = QByteArray( "note \"" ) + note + "\"\n";
			QByteArray save( s_save ), proj( s_proj );
			save.replace( "color 1 2 3\n", "color 1 2 3\n" + plain );
			proj.replace( "<molecule>\n", plain + "<molecule>\n" );
			save.replace( "\n", eol );
			proj.replace( "\n", eol );
			bool ok = false;
			try
			{
				Poky::SaveFile f;
				f.parse( save );
				Poky::ProjFile p;
				p.parse( proj );
				ok = f.peaks.size() == 2 && f.text.render() == save && p.saves.size() == 1 &&
					p.conditions.size() == 1;
				if( ok )
				{
					const Poky::Peak& k = f.peaks[0];
					ok = k.id == 1 && k.unknown.isEmpty() && k.fitLines.size() == 1 && k.labels.size() == 1 &&
						f.text.line( k.posLine ) == "pos 4.000 8.000" && f.text.line( k.fitLines[0] ) == "height 10 20";
				}
				if( ok )
				{
					// What moving the peak does: the note stays, byte for byte.
					const Poky::Peak& k = f.peaks[0];
					f.text.replace( k.posLine, "pos 4.300 8.900" );
					f.text.remove( k.fitLines[0] );
					QByteArray expected = save;
					expected.replace( QByteArray( "pos 4.000 8.000" ) + eol + "height 10 20" + eol,
						QByteArray( "pos 4.300 8.900" ) + eol );
					ok = f.text.render() == expected;
				}
			}catch( Poky::Error& e )
			{
				std::printf( "     %s\n", e.msg().toUtf8().constData() );
			}
			check( ok, ( "note " + QByteArray( note ).replace( '\n', "\\n" ) + ( eol[0] == '\r' ? ", CRLF" : "" ) ).constData() );
		}
	const QByteArray save( s_save );
	check( rejects( QByteArray( save ).replace( "color 1 2 3\n", "note \"x\n" ) ), "a note that is never closed" );
	check( rejects( QByteArray( save ).replace( "color 1 2 3\n", "note \"x\n" )
		.replace( "surprise 1\n", "note \"later\"\n" ) ), "a lost quote does not swallow the peaks up to the next note" );
}

int main( int argc, char** argv )
{
	qputenv( "POCA_SCREEN", "1366x768" );
	QApplication app( argc, argv );
	Gui::ScreenFit::install();

	const QByteArray lf( s_save );
	files( lf, "\n" );
	files( QByteArray( lf ).replace( "\n", "\r\n" ), "\r\n" );
	check( rejects( "not a save file\n" ), "another kind of file is refused" );
	check( rejects( lf.left( lf.indexOf( "<end ornament>" ) ) ), "a truncated file is refused" );
	check( rejects( QByteArray( lf ).replace( "pos 3.000 7.000", "pos 3.000" ) ), "a short position is refused" );

	damaged();
	notes();

	std::printf( "-- project\n" );
	Poky::ProjFile proj;
	proj.parse( s_proj );
	const Poky::Condition* c = proj.find( "M", "c" );
	check( proj.text.render() == s_proj && proj.saves.size() == 1 && c && c->resonances.size() == 1,
		"save files and resonances are read" );
	check( c && Poky::setResonancePpm( proj.text.line( c->resonances[0].line ), 4.125 ) ==
		"|A1|HA|      4.125         1H", "a new shift keeps the columns" );

	std::printf( "-- report dialog\n" );
	QStringList lines;
	for( int i = 0; i < 200; i++ )
		lines << QString( 400, 'x' );
	for( int confirm = 0; confirm < 2; confirm++ )
	{
		Poky::ReportDlg dlg( 0, "Report", lines, confirm );
		dlg.show();
		QTest::qWait( 300 );
		check( dlg.width() <= 1366 && dlg.height() <= 768 - 40, "opens within 1366x768" );
		dlg.resize( 320, 220 );
		QTest::qWait( 300 );
		check( dlg.width() == 320 && dlg.height() == 220, "can be shrunk to 320x220" );
		foreach( QPushButton* b, dlg.findChildren<QPushButton*>() )
			check( b->isVisible() && dlg.rect().contains( QRect( b->mapTo( &dlg, QPoint() ), b->size() ) ),
				"button stays visible" );
		check( !confirm || dlg.findChild<QDialogButtonBox*>()->button( QDialogButtonBox::Cancel )->isDefault(),
			"Cancel is the default of a confirmation" );
	}
	return s_failed ? 1 : 0;
}
