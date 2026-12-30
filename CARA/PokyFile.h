// POCA Copyright (c) 2026, The Regents of The University of Colorado
#ifndef POCA_POKYFILE_H
#define POCA_POKYFILE_H

/* This file is part of POCA, under the GNU General Public License version 3.
 *
 * Reading and patching of POKY / Sparky project (.proj) and save (.save) files.
 * A file is kept as its original lines, including the line ends; only lines that
 * are explicitly replaced, removed or inserted change. The format facts used here
 * are listed in docs/poky-format.md.
 */

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QString>
#include <QVector>

namespace Poky
{
	class Error
	{
	public:
		explicit Error( const QString& m ):d_msg(m) {}
		const QString& msg() const { return d_msg; }
	private:
		QString d_msg;
	};

	class Text
	{
	public:
		void load( const QByteArray& );
		int count() const { return d_lines.size(); }
		QByteArray line( int ) const; // without the line end
		void replace( int, const QByteArray& ); // keeps the line end
		void remove( int );
		void insertBefore( int, const QByteArray& );
		bool edited() const { return !d_replaced.isEmpty() || !d_inserted.isEmpty(); }
		QByteArray render() const;
	private:
		QList<QByteArray> d_lines;
		QMap<int,QByteArray> d_replaced; // a null array removes the line
		QMap<int,QList<QByteArray> > d_inserted;
		QByteArray d_eol;
	};

	struct Assign
	{
		QByteArray group, atom; // "?" for unassigned
		Assign():group("?"),atom("?") {}
		Assign( const QByteArray& g, const QByteArray& a ):group(g),atom(a) {}
		bool assigned() const { return group != "?" && atom != "?"; }
		bool operator==( const Assign& r ) const { return group == r.group && atom == r.atom; }
		bool operator!=( const Assign& r ) const { return !( *this == r ); }
	};

	struct Label
	{
		int textLine = -1, posLine = -1, xyLine = -1;
	};

	struct Peak
	{
		int begin = -1, end = -1; // lines [begin,end), children included
		int idLine = -1, posLine = -1, fqLine = -1, rsLine = -1;
		int attrEnd = -1; // first line after the peak's own attributes
		int id = -1;
		QVector<double> pos, fq; // fq empty if the peak is not aliased
		QVector<Assign> rs;
		QList<int> fitLines; // lines that are invalid once the peak moves
		QList<Label> labels;
		QByteArray unknown; // first attribute or child that is not understood
		double freq( int d ) const { return fq.isEmpty() ? pos[d] : fq[d]; }
	};

	struct SaveFile
	{
		Text text;
		QByteArray name, molecule, condition;
		int dim = 0;
		QVector<double> shift;
		int pathLine = -1, absPathLine = -1;
		QByteArray path, absPath;
		int ornamentEnd = -1; // "<end ornament>"
		int spectrumEnd = -1; // "<end spectrum>"
		QList<Peak> peaks;
		void parse( const QByteArray& );
	};

	struct Resonance
	{
		QByteArray group, atom, nucleus; // nucleus may be empty
		double ppm = 0;
		int line = -1;
	};

	struct Condition
	{
		QByteArray molecule, name;
		int resonanceEnd = -1; // "<end resonances>"
		QList<Resonance> resonances;
	};

	struct ProjFile
	{
		Text text;
		QList<QPair<int,QByteArray> > saves; // line, path as written
		QList<Condition> conditions;
		void parse( const QByteArray& );
		const Condition* find( const QByteArray& molecule, const QByteArray& condition ) const;
	};

	// The label POKY generates for an assignment, e.g. "Q4HA-HN" or "?-Q4HN".
	QByteArray autoLabel( const QVector<Assign>& );
	QByteArray rsLine( const QVector<Assign>& );
	QByteArray ppmList( const QVector<double>&, char sep = ' ' );
	// Replaces the number of a resonance line, keeping the columns after it.
	QByteArray setResonancePpm( const QByteArray& line, double ppm );
	QByteArray resonanceLine( const Resonance&, bool withNucleus );
}

#endif
