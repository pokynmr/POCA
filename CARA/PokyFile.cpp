// POCA Copyright (c) 2026, The Regents of The University of Colorado
/* This file is part of POCA, under the GNU General Public License version 3. */

#include "PokyFile.h"
#include <QRegularExpression>
#include <cmath>

using namespace Poky;

void Text::load( const QByteArray& data )
{
	d_lines.clear();
	d_replaced.clear();
	d_inserted.clear();
	int from = 0;
	while( from < data.size() )
	{
		int to = data.indexOf( '\n', from );
		to = ( to < 0 ) ? data.size() : to + 1;
		d_lines.append( data.mid( from, to - from ) );
		from = to;
	}
	d_eol = ( !d_lines.isEmpty() && d_lines.first().endsWith( "\r\n" ) ) ? "\r\n" : "\n";
}

static int eolLength( const QByteArray& l )
{
	if( l.endsWith( "\r\n" ) )
		return 2;
	return l.endsWith( '\n' ) ? 1 : 0;
}

QByteArray Text::line( int i ) const
{
	const QByteArray& l = d_lines[i];
	return l.left( l.size() - eolLength( l ) );
}

void Text::replace( int i, const QByteArray& s )
{
	const QByteArray& l = d_lines[i];
	d_replaced[i] = s + l.right( eolLength( l ) );
}

void Text::remove( int i ) { d_replaced[i] = QByteArray(); }

void Text::insertBefore( int i, const QByteArray& s )
{
	d_inserted[i].append( s + d_eol );
}

QByteArray Text::render() const
{
	QByteArray out;
	for( int i = 0; i <= d_lines.size(); i++ )
	{
		foreach( const QByteArray& s, d_inserted.value( i ) )
			out += s;
		if( i == d_lines.size() )
			break;
		QMap<int,QByteArray>::const_iterator r = d_replaced.find( i );
		out += ( r == d_replaced.end() ) ? d_lines[i] : r.value();
	}
	return out;
}

static QByteArray keyOf( const QByteArray& l )
{
	const int p = l.indexOf( ' ' );
	return p < 0 ? l : l.left( p );
}

static QByteArray valueOf( const QByteArray& l )
{
	const int p = l.indexOf( ' ' );
	return p < 0 ? QByteArray() : l.mid( p + 1 ).trimmed();
}

// The last line of the item starting at line i. That is i itself, except for a
// note with line breaks: POKY writes those as they are inside the quotes and
// doubles the quotes of the text, so the note ends at the first line with a
// quote left over.
static int lastLine( const Text& text, int i, const char* what )
{
	const QByteArray first = text.line(i);
	if( !first.startsWith( "note \"" ) )
		return i;
	// A note on one line only has to end with its closing quote.
	QByteArray s = first.mid( 6 ).trimmed();
	int n = 0;
	while( n < s.size() && s[s.size() - 1 - n] == '"' )
		n++;
	if( n % 2 )
		return i;
	for( int j = i + 1; j < text.count(); j++ )
	{
		s = text.line(j).trimmed();
		for( int k = s.indexOf( '"' ); k >= 0; k = s.indexOf( '"', k ) )
		{
			const int from = k;
			while( k < s.size() && s[k] == '"' )
				k++;
			if( ( k - from ) % 2 == 0 )
				continue;
			if( k == s.size() )
				return j;
			throw Error( QString( "The %1 is damaged: the note of line %2 is not closed" ).arg( what ).arg( i + 1 ) );
		}
	}
	throw Error( QString( "The %1 is truncated: the note of line %2 is not closed" ).arg( what ).arg( i + 1 ) );
}

// Every "<x>" has its "<end x>". A file cut off in the middle fails this.
static void checkBlocks( const Text& text, const char* what )
{
	static const QRegularExpression re( "^<(end )?([a-z]+(?: [a-z]+)*)>$" );
	QList<QByteArray> open;
	for( int i = 1; i < text.count(); i++ )
	{
		const QByteArray l = text.line(i);
		if( !l.startsWith( '<' ) )
		{
			i = lastLine( text, i, what );
			continue;
		}
		const QRegularExpressionMatch m = re.match( QString::fromLatin1( l ) );
		if( !m.hasMatch() )
		{
			if( !l.endsWith( '>' ) )
				throw Error( QString( "The %1 is truncated: line %2 is incomplete" ).arg( what ).arg( i + 1 ) );
			continue;
		}
		const QByteArray name = m.captured(2).toLatin1();
		if( m.captured(1).isEmpty() )
			open.append( name );
		else if( open.isEmpty() || open.takeLast() != name )
			throw Error( QString( "The %1 is damaged: line %2 closes a block that is not open" ).arg( what ).arg( i + 1 ) );
	}
	if( !open.isEmpty() )
		throw Error( QString( "The %1 is truncated: <%2> is not closed" )
			.arg( what, QString::fromLatin1( open.last() ) ) );
}

static void once( bool seen, const QByteArray& line )
{
	if( seen )
		throw Error( QString( "A second line \"%1\" for the same object" ).arg( QString::fromUtf8( line ) ) );
}

static QVector<double> numbers( const QByteArray& s, int count, const QByteArray& line )
{
	QVector<double> res;
	foreach( const QByteArray& w, s.simplified().split( ' ' ) )
	{
		bool ok = false;
		const double v = w.toDouble( &ok );
		if( !ok || !std::isfinite( v ) )
		{
			res.clear();
			break;
		}
		res.append( v );
	}
	if( res.size() != count )
		throw Error( QString( "Cannot read the line \"%1\"" ).arg( QString::fromUtf8( line ) ) );
	return res;
}

static QVector<Assign> assignments( const QByteArray& line, int dim )
{
	static const QRegularExpression re( "\\|([^|]*)\\|([^|]*)\\|" );
	QVector<Assign> res;
	QRegularExpressionMatchIterator i = re.globalMatch( QString::fromLatin1( valueOf( line ) ) );
	while( i.hasNext() )
	{
		const QRegularExpressionMatch m = i.next();
		res.append( Assign( m.captured(1).toLatin1(), m.captured(2).toLatin1() ) );
	}
	if( res.size() != dim )
		throw Error( QString( "Cannot read the assignment \"%1\"" ).arg( QString::fromUtf8( line ) ) );
	return res;
}

void SaveFile::parse( const QByteArray& data )
{
	*this = SaveFile();
	text.load( data );
	if( text.count() == 0 || !text.line(0).startsWith( "<sparky save file" ) )
		throw Error( "This is not a POKY or Sparky save file" );

	int i = 0;
	bool inSpectrum = false;
	bool attached = false;
	QList<QByteArray> seen;
	// Header of the spectrum, up to its views and ornaments.
	for( ; i < text.count(); i++ )
	{
		const QByteArray l = text.line(i);
		const int last = lastLine( text, i, "save file" );
		if( last != i )
		{
			i = last;
			continue;
		}
		if( l == "<spectrum>" )
			inSpectrum = true;
		else if( inSpectrum && ( l.startsWith( '<' ) && l != "<attached data>" && l != "<end attached data>" ) )
			break;
		else if( l == "<attached data>" || l == "<end attached data>" )
			attached = ( l == "<attached data>" );
		else if( inSpectrum && !attached )
		{
			const QByteArray k = keyOf(l), v = valueOf(l);
			if( k == "name" || k == "molecule" || k == "condition" || k == "pathname" ||
				k == "abspathname" || k == "dimension" || k == "shift" )
			{
				once( seen.contains( k ), l );
				seen.append( k );
			}
			if( k == "name" )
				name = v;
			else if( k == "molecule" )
				molecule = v;
			else if( k == "condition" )
				condition = v;
			else if( k == "pathname" )
			{
				path = v; pathLine = i;
			}else if( k == "abspathname" )
			{
				absPath = v; absPathLine = i;
			}else if( k == "dimension" )
				dim = v.toInt();
			else if( k == "shift" && dim > 0 )
				shift = numbers( v, dim, l );
		}
	}
	if( dim < 1 || dim > 8 || pathLine < 0 || name.isEmpty() )
		throw Error( "The save file has no spectrum name, dimension or data path" );
	if( shift.isEmpty() )
		shift.fill( 0.0, dim );

	bool inOrnament = false;
	// Open objects: index into peaks, or -1 for anything else.
	struct Open { int peak; int label; bool isLabel; };
	QList<Open> stack;
	Open cur = { -1, -1, false };
	bool have = false;
	int depth = 0;

	auto close = [&]( int line )
	{
		if( have && cur.peak >= 0 && !cur.isLabel )
		{
			Peak& p = peaks[cur.peak];
			p.end = line;
			if( p.attrEnd < 0 )
				p.attrEnd = line;
		}
		have = false;
	};

	for( ; i < text.count(); i++ )
	{
		const QByteArray l = text.line(i);
		// The later lines of a note are text, whatever they start with.
		const int last = lastLine( text, i, "save file" );
		if( last != i )
		{
			i = last;
			continue;
		}
		if( l == "<end spectrum>" )
			spectrumEnd = i;
		if( l == "<ornament>" )
		{
			inOrnament = true;
			continue;
		}
		if( !inOrnament )
			continue;
		if( l == "<end ornament>" )
		{
			close( i );
			if( depth != 0 )
				throw Error( "Unbalanced brackets among the ornaments of a save file" );
			ornamentEnd = i;
			inOrnament = false;
			continue;
		}
		if( l == "[" )
		{
			if( !have )
				throw Error( "A bracket without an object in a save file" );
			if( cur.peak >= 0 && !cur.isLabel && peaks[cur.peak].attrEnd < 0 )
				peaks[cur.peak].attrEnd = i;
			stack.append( cur );
			have = false;
			depth++;
			continue;
		}
		if( l == "]" )
		{
			close( i );
			if( stack.isEmpty() )
				throw Error( "Unbalanced brackets among the ornaments of a save file" );
			cur = stack.takeLast();
			have = true;
			depth--;
			continue;
		}
		const QByteArray k = keyOf(l), v = valueOf(l);
		if( k == "type" )
		{
			close( i );
			cur.peak = -1;
			cur.label = -1;
			cur.isLabel = false;
			have = true;
			// The peak this object is nested in, if any.
			const int parent = stack.isEmpty() ? -1 : stack.last().peak;
			if( v == "peak" )
			{
				Peak p;
				p.begin = i;
				peaks.append( p );
				cur.peak = peaks.size() - 1;
			}else if( parent >= 0 && !stack.last().isLabel )
			{
				if( v == "label" )
				{
					peaks[parent].labels.append( Label() );
					cur.peak = parent;
					cur.label = peaks[parent].labels.size() - 1;
					cur.isLabel = true;
				}else
					peaks[parent].unknown = l;
			}
			continue;
		}
		if( !have || cur.peak < 0 )
			continue;
		Peak& p = peaks[cur.peak];
		if( cur.isLabel )
		{
			Label& lb = p.labels[cur.label];
			if( k == "label" )
			{
				once( lb.textLine >= 0, l );
				lb.textLine = i;
			}else if( k == "pos" )
			{
				once( lb.posLine >= 0, l );
				if( dim == 2 || dim == 3 )
					numbers( v, dim, l );
				lb.posLine = i;
			}else if( k == "xy" )
			{
				// "xy a,b c,d"
				once( lb.xyLine >= 0, l );
				if( dim == 2 || dim == 3 ) // a pair for every ordered pair of axes
					numbers( v.simplified().replace( ',', ' ' ), 2 * dim * ( dim - 1 ), l );
				lb.xyLine = i;
			}
		}else if( p.attrEnd >= 0 )
		{
			// After the children. A position or assignment here would be ignored.
			if( k == "pos" || k == "fq" || k == "rs" )
				throw Error( QString( "The line \"%1\" is out of place in a peak" ).arg( QString::fromUtf8( l ) ) );
		}else if( k == "id" )
		{
			once( p.idLine >= 0, l );
			p.idLine = i;
			p.id = v.toInt();
		}else if( k == "pos" )
		{
			once( p.posLine >= 0, l );
			p.posLine = i;
			p.pos = numbers( v, dim, l );
		}else if( k == "fq" )
		{
			once( p.fqLine >= 0, l );
			p.fqLine = i;
			p.fq = numbers( v, dim, l );
		}else if( k == "rs" )
		{
			once( p.rsLine >= 0, l );
			p.rsLine = i;
			p.rs = assignments( l, dim );
		}else if( k == "height" || k == "linewidth" || k == "integral" || k == "gd" )
			p.fitLines.append( i );
		else if( k != "color" && k != "flags" && k != "note" && k != "al" )
			p.unknown = l;
	}
	if( inOrnament || depth != 0 )
		throw Error( "The ornaments of a save file do not end" );
	if( spectrumEnd < 0 )
		throw Error( "The save file is truncated" );
	checkBlocks( text, "save file" );
	for( int n = 0; n < peaks.size(); n++ )
	{
		Peak& p = peaks[n];
		if( p.posLine < 0 )
			throw Error( "A peak without a position in a save file" );
		if( p.rs.isEmpty() )
			p.rs.fill( Assign(), dim );
	}
}

void ProjFile::parse( const QByteArray& data )
{
	*this = ProjFile();
	text.load( data );
	if( text.count() == 0 || !text.line(0).startsWith( "<sparky project file" ) )
		throw Error( "This is not a POKY or Sparky project file" );
	checkBlocks( text, "project file" );
	static const QRegularExpression res( "^\\|([^|]*)\\|([^|]*)\\|\\s+(\\S+)(?:\\s+(\\S+))?\\s*$" );
	bool inSaves = false, inResonances = false, inCondition = false;
	QByteArray molecule;
	for( int i = 0; i < text.count(); i++ )
	{
		const QByteArray l = text.line(i);
		const int last = lastLine( text, i, "project file" );
		if( last != i )
		{
			i = last;
			continue;
		}
		if( l == "<savefiles>" )
			inSaves = true;
		else if( l == "<end savefiles>" )
			inSaves = false;
		else if( inSaves )
			saves.append( qMakePair( i, l ) );
		else if( l == "<molecule>" )
			molecule.clear();
		else if( l == "<condition>" )
		{
			Condition c;
			c.molecule = molecule;
			conditions.append( c );
			inCondition = true;
		}else if( l == "<end condition>" )
			inCondition = false;
		else if( l == "<resonances>" )
			inResonances = inCondition;
		else if( l == "<end resonances>" )
		{
			if( inResonances )
				conditions.last().resonanceEnd = i;
			inResonances = false;
		}else if( inResonances )
		{
			const QRegularExpressionMatch m = res.match( QString::fromLatin1( l ) );
			bool ok = false;
			Resonance r;
			r.ppm = m.captured(3).toDouble( &ok );
			if( !m.hasMatch() || !ok || !std::isfinite( r.ppm ) )
				throw Error( QString( "Cannot read the resonance \"%1\"" ).arg( QString::fromUtf8( l ) ) );
			r.group = m.captured(1).toLatin1();
			r.atom = m.captured(2).toLatin1();
			r.nucleus = m.captured(4).toLatin1();
			r.line = i;
			conditions.last().resonances.append( r );
		}else if( keyOf(l) == "name" )
		{
			if( inCondition && conditions.last().name.isEmpty() )
				conditions.last().name = valueOf(l);
			else if( !inCondition && molecule.isEmpty() )
				molecule = valueOf(l);
		}
	}
	if( saves.isEmpty() )
		throw Error( "The project lists no save file" );
}

const Condition* ProjFile::find( const QByteArray& molecule, const QByteArray& condition ) const
{
	for( int i = 0; i < conditions.size(); i++ )
		if( conditions[i].molecule == molecule && conditions[i].name == condition )
			return &conditions[i];
	return 0;
}

QByteArray Poky::autoLabel( const QVector<Assign>& rs )
{
	QByteArray res, last;
	for( int i = 0; i < rs.size(); i++ )
	{
		if( i )
			res += '-';
		if( !rs[i].assigned() )
		{
			res += '?';
			last.clear();
			continue;
		}
		if( rs[i].group != last )
			res += rs[i].group;
		res += rs[i].atom;
		last = rs[i].group;
	}
	return res;
}

QByteArray Poky::rsLine( const QVector<Assign>& rs )
{
	QByteArray res = "rs";
	foreach( const Assign& a, rs )
		res += " |" + a.group + "|" + a.atom + "|";
	return res;
}

QByteArray Poky::ppmList( const QVector<double>& v, char sep )
{
	QByteArray res;
	for( int i = 0; i < v.size(); i++ )
	{
		if( i )
			res += sep;
		res += QByteArray::number( v[i], 'f', 3 );
	}
	return res;
}

QByteArray Poky::setResonancePpm( const QByteArray& line, double ppm )
{
	static const QRegularExpression re( "^(\\|[^|]*\\|[^|]*\\|\\s+)(\\S+)( *)(.*)$" );
	const QRegularExpressionMatch m = re.match( QString::fromLatin1( line ) );
	if( !m.hasMatch() )
		return line;
	const QString num = QString::number( ppm, 'g', 6 );
	QString pad = m.captured(3);
	if( !m.captured(4).isEmpty() )
		pad = QString( qMax( 1, int( m.captured(2).size() + pad.size() - num.size() ) ), ' ' );
	return ( m.captured(1) + num + pad + m.captured(4) ).toLatin1();
}

QByteArray Poky::resonanceLine( const Resonance& r, bool withNucleus )
{
	QByteArray head = "|" + r.group + "|" + r.atom + "|";
	head = head.leftJustified( 12 ) + " ";
	QByteArray num = QByteArray::number( r.ppm, 'g', 6 );
	if( withNucleus && !r.nucleus.isEmpty() )
		return head + num.leftJustified( 13 ) + " " + r.nucleus;
	return head + num;
}
