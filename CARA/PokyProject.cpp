// POCA Copyright (c) 2026, The Regents of The University of Colorado
/* This file is part of POCA, under the GNU General Public License version 3. */

#include "PokyProject.h"
#include "AidaApplication.h"
#include <Spec/Factory.h>
#include <Spec/PeakList.h>
#include <Spec/Project.h>
#include <Spec/SpectrumPeer.h>
#include <Spec/SpectrumType.h>
#include <Spec/SpinSystem.h>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <algorithm>
#include <cmath>

using namespace Poky;
using namespace Spec;

static const char* s_group = "PokyGroup";	// attribute of a spin system
static const double s_same = 6e-4;			// ppm, files hold three decimals

typedef QByteArray Key; // molecule, condition, group, atom

// The spectra POCA shows and edits; others are copied unchanged.
static bool shown( int dim ) { return dim == 2 || dim == 3; }

static Key makeKey( const QByteArray& mol, const QByteArray& cond, const Assign& a )
{
	return mol + '\t' + cond + '\t' + a.group + '\t' + a.atom;
}
static Assign keyAssign( const Key& k )
{
	const QList<QByteArray> p = k.split( '\t' );
	if( p.size() != 4 )
		throw Error( "The POCA sidecar holds a damaged resonance name" );
	return Assign( p[2], p[3] );
}
static QByteArray keyName( const Key& k )
{
	const Assign a = keyAssign( k );
	return a.group + " " + a.atom;
}
static QByteArray projectName( const QByteArray& mol, const QByteArray& cond )
{
	if( mol.isEmpty() && cond.isEmpty() )
		return "POKY";
	return ( mol + " " + cond ).trimmed();
}

// True if the two are the same shift at the six digits of a project file. Spins
// hold floats, so comparing the printed digits would not do.
static bool samePpm( double a, double b )
{
	const double digit = b != 0 ? std::pow( 10.0, std::floor( std::log10( std::fabs( b ) ) ) - 5 ) : 0;
	return std::fabs( a - b ) <= 0.5 * digit + 2e-5;
}
static QByteArray readAll( const QString& path )
{
	QFile f( path );
	if( !f.open( QIODevice::ReadOnly ) )
		throw Error( QString( "Cannot read %1" ).arg( path ) );
	return f.readAll();
}
static void writeAll( const QString& path, const QByteArray& data )
{
	QFile f( path );
	if( !f.open( QIODevice::WriteOnly ) || f.write( data ) != data.size() || !f.flush() )
		throw Error( QString( "Cannot write %1" ).arg( path ) );
}
static QByteArray hashOf( const QString& path )
{
	QFile f( path );
	QCryptographicHash h( QCryptographicHash::Sha256 );
	if( !f.open( QIODevice::ReadOnly ) || !h.addData( &f ) )
		throw Error( QString( "Cannot read %1" ).arg( path ) );
	return h.result();
}
static QString resolve( const QString& dir, const QByteArray& path )
{
	const QString p = QString::fromUtf8( path );
	return QFileInfo( QFileInfo( p ).isAbsolute() ? p : dir + "/" + p ).canonicalFilePath();
}
// map.json is only written by POCA, together with work.cara.
static QString digestOf( QJsonObject map )
{
	map.remove( "check" );
	return QString::fromLatin1( QCryptographicHash::hash(
		QJsonDocument( map ).toJson( QJsonDocument::Compact ), QCryptographicHash::Sha256 ).toHex() );
}
static QString sidecarOf( const QString& proj )
{
	const QFileInfo i( proj );
	return i.path() + "/" + i.completeBaseName() + ".poca";
}

void Session::prepare( const QString& path )
{
	QString why;
	bool busy = false;
	const Lock::Ref lock = Lock::acquire( path, &why, &busy );
	if( lock )
		d_locks.append( lock );
	else
	{
		// Without the lock the files may be shown but never written over.
		if( d_readOnly.isEmpty() )
			d_readOnly = why;
		if( busy )
		{
			if( !pendingRecord( path ).isEmpty() )
				throw Error( QString( "A save of %1 was interrupted and cannot be undone now: %2." ).arg( path, why ) );
			return;
		}
		// Locking does not work here: recovery still runs, as in POKY.
	}
	recover( path );
	if( !Lock::localFileSystem( path ) && d_readOnly.isEmpty() )
		d_readOnly = QString( "%1 is not on a local disk, so a lock cannot be relied on" ).arg( path );
}

// What this build may update in place: files written by POKY 0.1.
static bool currentPoky( const Text& text, const char* kind )
{
	return text.count() > 1 && text.line(0) == QByteArray( "<sparky " ) + kind + " file by poky!>" &&
		text.line(1) == "<version 0.1>";
}

void Session::readFiles( const QString& proj )
{
	QString& projPath = d_projPath;
	QByteArray& projBytes = d_projBytes;
	ProjFile& pf = d_proj;
	QList<Doc>& docs = d_docs;
	projPath = QFileInfo( proj ).canonicalFilePath();
	if( projPath.isEmpty() )
		throw Error( QString( "Cannot find %1" ).arg( proj ) );
	prepare( projPath );
	projBytes = readAll( projPath );
	pf.parse( projBytes );
	docs.clear();
	const QString projDir = QFileInfo( projPath ).path();
	for( int i = 0; i < pf.saves.size(); i++ )
	{
		Doc d;
		d.path = resolve( projDir, pf.saves[i].second );
		if( d.path.isEmpty() )
			throw Error( QString( "The save file %1 listed in the project does not exist" )
				.arg( QString::fromUtf8( pf.saves[i].second ) ) );
		prepare( d.path );
		d.bytes = readAll( d.path );
		try
		{
			d.file.parse( d.bytes );
		}catch( Error& e )
		{
			throw Error( d.path + ": " + e.msg() );
		}
		const QString dir = QFileInfo( d.path ).path();
		const QString rel = resolve( dir, d.file.path );
		const QString abs = d.file.absPath.isEmpty() ? QString() : resolve( dir, d.file.absPath );
		d.data = rel.isEmpty() ? abs : rel;
		if( d.data.isEmpty() )
			throw Error( QString( "%1: the spectrum %2 does not exist" )
				.arg( d.path, QString::fromUtf8( d.file.path ) ) );
		if( !rel.isEmpty() && !abs.isEmpty() && rel != abs && hashOf( rel ) != hashOf( abs ) )
			throw Error( QString( "%1 names two different spectra:\n%2\n%3\n"
				"Remove the wrong one in POKY first." ).arg( d.path, rel, abs ) );
		if( shown( d.file.dim ) && !d.data.endsWith( ".ucsf", Qt::CaseInsensitive ) )
			throw Error( QString( "%1: only UCSF spectra are supported, not %2" ).arg( d.path, d.data ) );
		d.project = projectName( d.file.molecule, d.file.condition );
		if( !currentPoky( d.file.text, "save" ) && d_readOnly.isEmpty() )
			d_readOnly = QString( "%1 was not written by POKY 0.1" ).arg( d.path );
		docs.append( d );
	}
	if( !currentPoky( pf.text, "project" ) && d_readOnly.isEmpty() )
		d_readOnly = QString( "%1 was not written by POKY 0.1" ).arg( projPath );
	bool anyShown = false;
	foreach( const Doc& d, docs )
		anyShown = anyShown || shown( d.file.dim );
	if( !anyShown )
		throw Error( "The project has no 2D or 3D spectrum. POCA reads only those of a POKY project." );
	QList<const QList<Resonance>*> lists;
	foreach( const Condition& c, pf.conditions )
	{
		QSet<QByteArray> seen;
		foreach( const Resonance& r, c.resonances )
		{
			const QByteArray k = r.group + '|' + r.atom;
			if( seen.contains( k ) )
				throw Error( QString( "The resonance %1 %2 is listed twice" )
					.arg( QString::fromLatin1( r.group ), QString::fromLatin1( r.atom ) ) );
			seen.insert( k );
		}
	}
	foreach( const Doc& d, docs )
		foreach( const Poky::Peak& p, d.file.peaks )
			foreach( const Assign& a, p.rs )
				foreach( char ch, a.group + a.atom )
					if( uchar( ch ) > 126 || uchar( ch ) < 32 )
						throw Error( "Group or atom names that are not plain ASCII are not supported" );
}

//////////////////////////////////////////////////////////////////////////////
// Objects of the repository

namespace
{
	// The POKY name of a spin, or an unassigned one if it has none.
	Assign nameOf( Spin* s )
	{
		if( s == 0 || s->getSystem() == 0 || s->getLabel().isNull() || s->getLabel().getOffset() != 0 )
			return Assign();
		Root::Any v;
		if( !s->getSystem()->getFieldValue( s_group, v ) || v.isNull() )
			return Assign();
		return Assign( QByteArray( v.getCStr() ), QByteArray( s->getLabel().getTag().data() ) );
	}

	AtomType atomOf( const QByteArray& nucleus )
	{
		return AtomType( AtomType::parseLabel( nucleus.constData() ) );
	}

	Spin* addSpin( Project* pro, const Assign& name, double ppm, AtomType atom,
		QMap<QByteArray,SpinSystem*>& systems )
	{
		SpinBase* sb = pro->getSpins();
		SpinSystem* sys = systems.value( name.group );
		if( sys == 0 )
		{
			sys = sb->addSystem();
			sys->setFieldValue( s_group, Root::Any( name.group.constData() ) );
			systems[name.group] = sys;
		}
		Spin* s = sb->addSpin( atom, ppm );
		if( !sb->assignSpin( sys, s ) || !sb->setLabel( s, SpinLabel( name.atom.constData() ) ) )
			throw Error( QString( "Cannot add the resonance %1 %2" )
				.arg( QString::fromLatin1( name.group ), QString::fromLatin1( name.atom ) ) );
		return s;
	}

	QMap<QByteArray,SpinSystem*> systemsOf( Project* pro )
	{
		QMap<QByteArray,SpinSystem*> res;
		const SpinBase::SpinSystemMap& m = pro->getSpins()->getSystems();
		for( SpinBase::SpinSystemMap::const_iterator i = m.begin(); i != m.end(); ++i )
		{
			Root::Any v;
			if( (*i).second->getFieldValue( s_group, v ) && !v.isNull() )
				res[ v.getCStr() ] = (*i).second;
		}
		return res;
	}

	Project* findProject( Repository* rep, const QByteArray& name )
	{
		return rep->findProject( name.constData() );
	}

	PeakList* findList( Project* pro, Root::Index id )
	{
		const Project::PeakListMap& m = pro->getPeakLists();
		Project::PeakListMap::const_iterator i = m.find( id );
		return i == m.end() ? 0 : (*i).second.deref();
	}

	PeakPos toPos( const QVector<double>& v )
	{
		PeakPos p;
		for( int d = 0; d < v.size(); d++ )
			p[d] = v[d];
		return p;
	}

	// Adds the spectrum of a save file and an empty peak list for it.
	void addSpectrum( Project* pro, const QByteArray& name, const QString& data,
		const SaveFile& f, Root::Index& specId, Root::Index& listId )
	{
		Repository* rep = pro->getRepository();
		Root::Ref<Spectrum> spec = Factory::createSpectrum( data );
		if( spec == 0 || spec->getDimCount() != f.dim )
			throw Error( QString( "Cannot open the %1D spectrum %2" ).arg( f.dim ).arg( data ) );
		QByteArray typeName = "POKY";
		for( Dimension d = 0; d < f.dim; d++ )
			typeName += QByteArray( " " ) + spec->getColor( d ).getIsoLabel();
		SpectrumType* type = 0;
		Repository::SpectrumTypeMap::const_iterator t =
			rep->getSpecTypes().find( typeName.constData() );
		if( t != rep->getSpecTypes().end() )
			type = (*t).second;
		else
		{
			type = new SpectrumType( typeName, f.dim );
			for( Dimension d = 0; d < f.dim; d++ )
				type->setColor( d, spec->getColor( d ) );
			rep->addSpectrumType( type );
		}
		SpectrumPeer* peer = new SpectrumPeer( spec );
		peer->setType( type );
		peer->setName( name.constData() );
		for( Dimension d = 0; d < f.dim; d++ )
			peer->setOffset( d, f.shift[d] );
		specId = pro->addSpectrum( peer );
		PeakList* pl = new PeakList( peer );
		pl->setName( name.constData() );
		listId = pro->addPeakList( pl );
	}

	Spec::Peak* addPeak( PeakList* pl, Spectrum* spec, const QVector<double>& pos, Root::Index id )
	{
		Spec::Peak::Position pp;
		pp.d_pos = toPos( pos );
		return pl->addPosition( pp, spec, id );
	}

	// The label nested in a peak, at the peak; "xy" has one pair of coordinates
	// for every ordered pair of axes: 1,2 2,1 or 1,2 1,3 2,1 2,3 3,1 3,2.
	QList<QPair<int,int> > axisPairs( int dim )
	{
		QList<QPair<int,int> > res;
		for( int x = 0; x < dim; x++ )
			for( int y = 0; y < dim; y++ )
				if( x != y )
					res.append( qMakePair( x, y ) );
		return res;
	}
	QList<QByteArray> labelBlock( const QVector<double>& pos, const QVector<Assign>& rs )
	{
		QByteArray xy = "xy";
		for( const auto& a : axisPairs( pos.size() ) )
			xy += " " + ppmList( QVector<double>{ pos[a.first], pos[a.second] }, ',' );
		return QList<QByteArray>() << "[" << "type label" << "color 2 0 0 white" << "flags 0 0 0 1"
			<< "mode 2" << "pos " + ppmList( pos ) << "label " + autoLabel( rs ) << xy << "]";
	}

	QByteArray describe( const QByteArray& spectrum, const QVector<double>& pos, const QVector<Assign>& rs )
	{
		return spectrum + " " + ppmList( pos, ',' ) + " " + autoLabel( rs );
	}
}

QByteArray Poky::spinName( Spin* s )
{
	const Assign a = nameOf( s );
	return a.assigned() ? a.group + " " + a.atom : QByteArray();
}

Spin* Poky::findSpin( SpinBase* sb, const QByteArray& group, const QByteArray& atom )
{
	const SpinBase::SpinMap& m = sb->getSpins();
	for( SpinBase::SpinMap::const_iterator i = m.begin(); i != m.end(); ++i )
		if( nameOf( (*i).second ) == Assign( group, atom ) )
			return (*i).second;
	return 0;
}

Spin* Poky::createSpin( SpinBase* sb, const QByteArray& group, const QByteArray& atom,
	double ppm, const AtomType& type )
{
	QMap<QByteArray,SpinSystem*> systems = systemsOf( sb->getOwner() );
	return addSpin( sb->getOwner(), Assign( group, atom ), ppm, type, systems );
}

QList<Session::Shown> Session::spectra() const
{
	QList<Shown> res;
	foreach( const Doc& d, d_docs )
		if( d.list != 0 )
		{
			Shown s = { d.spectrum, d.list, d.project };
			res.append( s );
		}
	return res;
}

//////////////////////////////////////////////////////////////////////////////
// Open

Session* Session::open( AidaApplication* app, const QString& proj, QStringList& notes,
	Confirm confirm, void* context )
{
	QScopedPointer<Session> s( new Session() );
	s->readFiles( proj );

	const QString sidecar = sidecarOf( s->d_projPath );
	const bool restore = QFileInfo( sidecar + "/map.json" ).isFile();
	if( !restore && QFileInfo::exists( sidecar + "/work.cara" ) )
		throw Error( QString( "%1 has a work.cara but no map.json. Move the folder away to open the plain POKY data." )
			.arg( sidecar ) );
	foreach( const QString& name, QStringList() << sidecar + "/work.cara" << sidecar + "/map.json" )
		if( QFileInfo( name ).isFile() )
			s->d_side[name] = readAll( name );
	QJsonObject map;
	if( restore )
	{
		if( !QFileInfo( sidecar + "/work.cara" ).isFile() )
			throw Error( QString( "%1 has no work.cara. Move the folder away to open the plain POKY data." ).arg( sidecar ) );
		map = QJsonDocument::fromJson( readAll( sidecar + "/map.json" ) ).object();
		if( map.value( "version" ).toInt() != 1 )
			throw Error( QString( "%1/map.json cannot be read" ).arg( sidecar ) );
		if( !map.contains( "check" ) )
			throw Error( QString( "%1/map.json was written by an older build of POCA, in a format this one does not read. "
				"Move the folder away to open the plain POKY data; what only the sidecar holds is not carried over." )
				.arg( sidecar ) );
		if( map.value( "check" ).toString() != digestOf( map ) )
			throw Error( QString( "%1/map.json is damaged or was changed by hand. Restore it, or move the folder away "
				"to open the plain POKY data." ).arg( sidecar ) );
		app->openRepository( QString( sidecar + "/work.cara" ).toUtf8().constData() );
	}else
		app->newRepository();
	s->d_rep = app->getRep();
	Repository* rep = s->d_rep;

	QMap<QString,QJsonObject> saved; // by save file name
	foreach( const QJsonValue& v, map.value( "saves" ).toArray() )
		saved[ v.toObject().value( "file" ).toString() ] = v.toObject();
	const QJsonObject spinMap = map.value( "spins" ).toObject();
	for( QJsonObject::const_iterator i = spinMap.begin(); i != spinMap.end(); ++i )
		s->d_spins[ i.key().toUtf8() ] = i.value().toInt();

	// Projects, one for each molecule and condition
	QMap<QByteArray,QPair<QByteArray,QByteArray> > projects;
	foreach( const Condition& c, s->d_proj.conditions )
		projects[ projectName( c.molecule, c.name ) ] = qMakePair( c.molecule, c.name );
	foreach( const Doc& d, s->d_docs )
	{
		projects[ d.project ] = qMakePair( d.file.molecule, d.file.condition );
		bool assigned = false;
		foreach( const Poky::Peak& p, d.file.peaks )
			foreach( const Assign& a, p.rs )
				assigned = assigned || a.assigned();
		if( assigned && s->d_proj.find( d.file.molecule, d.file.condition ) == 0 )
			throw Error( QString( "%1 has assignments, but the project has no molecule %2 with condition %3" )
				.arg( d.path, QString::fromUtf8( d.file.molecule ), QString::fromUtf8( d.file.condition ) ) );
	}
	foreach( const QByteArray& name, projects.keys() )
		if( findProject( rep, name ) == 0 )
			rep->addProject( new Project( rep, name.constData() ) );

	// Resonances: the files win over what the sidecar holds.
	foreach( const QByteArray& name, projects.keys() )
	{
		const QByteArray mol = projects[name].first, cond = projects[name].second;
		Project* pro = findProject( rep, name );
		QMap<QByteArray,SpinSystem*> systems = systemsOf( pro );

		QList<Resonance> wanted;
		const Condition* c = s->d_proj.find( mol, cond );
		if( c )
			wanted = c->resonances;
		// Names that only peaks know
		QMap<QByteArray,QVector<double> > used;
		QMap<QByteArray,QByteArray> nucleus;
		foreach( const Doc& d, s->d_docs )
		{
			if( d.file.molecule != mol || d.file.condition != cond )
				continue;
			QVector<QByteArray> iso( d.file.dim );
			if( shown( d.file.dim ) )
			{
				Root::Ref<Spectrum> spec = Factory::createSpectrum( d.data );
				if( spec == 0 )
					throw Error( QString( "Cannot open the spectrum %1" ).arg( d.data ) );
				for( Dimension i = 0; i < d.file.dim; i++ )
					iso[i] = spec->getColor( i ).getIsoLabel();
			}
			foreach( const Poky::Peak& p, d.file.peaks )
				for( int i = 0; i < d.file.dim; i++ )
					if( p.rs[i].assigned() )
					{
						const Key k = p.rs[i].group + '|' + p.rs[i].atom;
						used[k].append( p.freq( i ) );
						if( !iso[i].isEmpty() )
							nucleus[k] = iso[i];
					}
		}
		QSet<QByteArray> listed;
		foreach( const Resonance& r, wanted )
			listed.insert( r.group + '|' + r.atom );
		foreach( const QByteArray& k, used.keys() )
			if( !listed.contains( k ) )
			{
				Resonance r;
				const int bar = k.indexOf( '|' );
				r.group = k.left( bar );
				r.atom = k.mid( bar + 1 );
				foreach( double v, used[k] )
					r.ppm += v / used[k].size();
				wanted.append( r );
			}
		foreach( const Resonance& r, wanted )
		{
			const Assign a( r.group, r.atom );
			const Key key = makeKey( mol, cond, a );
			Spin* spin = pro->getSpins()->getSpin( s->d_spins.value( key ) );
			if( spin && nameOf( spin ) != a )
				spin = 0;
			if( spin == 0 )
			{
				const QByteArray iso = r.nucleus.isEmpty() ?
					nucleus.value( r.group + '|' + r.atom ) : r.nucleus;
				spin = addSpin( pro, a, r.ppm, atomOf( iso ), systems );
			}else
				pro->getSpins()->setShift( spin, r.ppm );
			s->d_spins[key] = spin->getId();
		}
	}

	// Spectra and peaks
	QSet<QString> seenFiles;
	for( int n = 0; n < s->d_docs.size(); n++ )
	{
		Doc& d = s->d_docs[n];
		const QByteArray mol = d.file.molecule, cond = d.file.condition;
		Project* pro = findProject( rep, d.project );
		if( !shown( d.file.dim ) )
		{
			notes << QString( "%1 is a %2D spectrum: it is not shown, and is copied unchanged when saving." )
				.arg( QString::fromUtf8( d.file.name ) ).arg( d.file.dim );
			continue;
		}
		const QString fileName = QFileInfo( d.path ).fileName();
		seenFiles.insert( fileName );
		const QJsonObject old = saved.value( fileName );
		if( old.isEmpty() )
			addSpectrum( pro, d.file.name, d.data, d.file, d.spectrum, d.list );
		else
		{
			d.spectrum = old.value( "spectrum" ).toInt();
			d.list = old.value( "list" ).toInt();
		}
		SpectrumPeer* peer = pro->getSpec( d.spectrum );
		PeakList* pl = findList( pro, d.list );
		if( peer == 0 || pl == 0 )
			throw Error( QString( "The sidecar %1 does not fit the project: no spectrum or peak list for %2" )
				.arg( sidecar, fileName ) );
		if( hashOf( QString::fromUtf8( peer->getFilePath() ) ) != hashOf( d.data ) )
			throw Error( QString( "The spectrum of %1 is not the one the POCA sidecar was made with" ).arg( fileName ) );
		// A name changed in POKY wins; a name changed in POCA is kept.
		if( !old.isEmpty() && old.value( "name" ).toString() != QString::fromUtf8( d.file.name ) )
		{
			peer->setName( d.file.name.constData() );
			pl->setName( d.file.name.constData() );
		}
		for( Dimension i = 0; i < d.file.dim; i++ )
			peer->setOffset( i, d.file.shift[i] );

		// Match the peaks of the file with those POCA saved; POKY renumbers ids.
		const QJsonArray base = old.value( "peaks" ).toArray();
		QVector<Root::Index> baseId;
		QVector<QVector<double> > basePos;
		QVector<QByteArray> baseRs;
		foreach( const QJsonValue& v, base )
		{
			const QJsonObject o = v.toObject();
			baseId.append( o.value( "id" ).toInt() );
			QVector<double> p;
			foreach( const QJsonValue& x, o.value( "pos" ).toArray() )
				p.append( x.toDouble() );
			basePos.append( p );
			baseRs.append( o.value( "rs" ).toString().toLatin1() );
		}
		const int count = d.file.peaks.size();
		d.ids.fill( 0, count );
		QVector<bool> taken( base.size(), false );
		auto samePos = [&]( int f, int b )
		{
			for( int i = 0; i < d.file.dim; i++ )
				if( std::fabs( d.file.peaks[f].pos[i] - basePos[b].value( i ) ) > s_same )
					return false;
			return true;
		};
		auto sameRs = [&]( int f, int b ) { return rsLine( d.file.peaks[f].rs ) == baseRs[b]; };
		// pass 0: unchanged; 1: assignment changed; 2: moved
		for( int pass = 0; pass < 3; pass++ )
		{
			auto match = [&]( int f, int b )
			{
				if( pass == 0 )
					return samePos( f, b ) && sameRs( f, b );
				if( pass == 1 )
					return samePos( f, b );
				const QVector<Assign>& rs = d.file.peaks[f].rs;
				return sameRs( f, b ) && std::all_of( rs.begin(), rs.end(),
					[]( const Assign& a ) { return a.assigned(); } );
			};
			for( int f = 0; f < count; f++ )
			{
				if( d.ids[f] != 0 )
					continue;
				QList<int> cand;
				for( int b = 0; b < base.size(); b++ )
					if( !taken[b] && match( f, b ) )
						cand.append( b );
				if( pass > 0 && cand.size() == 1 )
				{
					int others = 0;
					for( int g = 0; g < count; g++ )
						if( d.ids[g] == 0 && match( g, cand.first() ) )
							others++;
					if( others != 1 )
						continue;
				}else if( pass > 0 || cand.isEmpty() )
					continue;
				taken[cand.first()] = true;
				d.ids[f] = baseId[cand.first()];
			}
		}
		QStringList gone, added;
		for( int b = 0; b < base.size(); b++ )
			if( !taken[b] )
				gone << QString::fromLatin1( fileName.toLatin1() + " " + ppmList( basePos[b], ',' ) + " " + baseRs[b] );
		for( int f = 0; f < count; f++ )
			if( d.ids[f] == 0 && !old.isEmpty() )
				added << QString::fromLatin1( describe( d.file.name, d.file.peaks[f].pos, d.file.peaks[f].rs ) );
		if( !gone.isEmpty() && !added.isEmpty() )
		{
			QStringList lines;
			lines << "POCA cannot tell whether these peaks were changed in POKY or deleted and new ones picked. "
				"Continue treats them as deleted and new: anything only POCA knows about the old peaks is lost."
				<< "No longer in the file:\n" + gone.join( "\n" ) << "New in the file:\n" + added.join( "\n" );
			if( !confirm( context, "POKY peaks cannot be matched", lines ) )
				throw Error( "Opening was cancelled" );
		}else if( !gone.isEmpty() )
			notes << "Deleted in POKY, removed here:\n" + gone.join( "\n" );
		else if( !added.isEmpty() )
			notes << "New in POKY:\n" + added.join( "\n" );
		for( int b = 0; b < base.size(); b++ )
			if( !taken[b] && pl->getPeak( baseId[b] ) )
				pl->deletePosition( pl->getPeak( baseId[b] ) );

		for( int f = 0; f < count; f++ )
		{
			const Poky::Peak& p = d.file.peaks[f];
			Spec::Peak* peak = d.ids[f] ? pl->getPeak( d.ids[f] ) : 0;
			if( peak == 0 )
				peak = addPeak( pl, peer, p.pos, old.isEmpty() ? Root::Index( f + 1 ) : 0 );
			else
				pl->setPos( peak, toPos( p.pos ), peer );
			d.ids[f] = peak->getId();
			Spec::Peak::Assig ass = peak->getAssig();
			for( int i = 0; i < d.file.dim; i++ )
			{
				Root::Index id = 0;
				if( p.rs[i].assigned() )
					id = s->d_spins.value( makeKey( mol, cond, p.rs[i] ) );
				// An assignment to a spin POKY has no name for stays.
				else if( ass[i] && !nameOf( pro->getSpins()->getSpin( ass[i] ) ).assigned() )
					id = ass[i];
				ass[i] = id;
			}
			pl->setAssig( peak, ass );
		}
	}
	foreach( const QString& file, saved.keys() )
		if( !seenFiles.contains( file ) )
			notes << QString( "%1 is no longer in the POKY project. Its spectrum and peaks remain in POCA only." ).arg( file );
	if( s->d_readOnly.contains( "another program" ) || s->d_readOnly.contains( "cannot be" ) )
		notes << s->d_readOnly + ". Do not edit it in both programs: save with Save As into a new folder.";
	return s.take();
}

//////////////////////////////////////////////////////////////////////////////
// What Save As leaves out of the POKY files

static int fieldCount( const Root::Object* o )
{
	return o->getFieldValues().size();
}

QStringList Session::pocaOnly() const
{
	QStringList res;
	QSet<QByteArray> fromPoky;
	foreach( const Condition& c, d_proj.conditions )
		fromPoky.insert( projectName( c.molecule, c.name ) );
	foreach( const Doc& d, d_docs )
		fromPoky.insert( d.project );

	for( Repository::ProjectMap::const_iterator p = d_rep->getProjects().begin(); p != d_rep->getProjects().end(); ++p )
	{
		Project* pro = (*p).second;
		const QByteArray name( pro->getName().data() );
		const QString in = QString::fromUtf8( name );
		if( !fromPoky.contains( name ) )
		{
			res << QString( "the project \"%1\" added in POCA, with everything in it" ).arg( in );
			continue;
		}
		if( fieldCount( pro ) > 0 )
			res << QString( "%1: attributes or comments of the project" ).arg( in );
		auto add = [&]( int n, const char* what )
		{
			if( n > 0 )
				res << QString( "%1: %2 %3" ).arg( in ).arg( n ).arg( what );
		};

		for( Project::SpectrumMap::const_iterator s = pro->getSpectra().begin(); s != pro->getSpectra().end(); ++s )
		{
			const Doc* doc = 0;
			foreach( const Doc& d, d_docs )
				if( d.project == name && d.spectrum == (*s).first )
					doc = &d;
			const QString now = QString::fromUtf8( (*s).second->getName() );
			if( doc != 0 && fieldCount( (*s).second ) > 0 )
				res << QString( "%1: attributes or comments of the spectrum \"%2\"" ).arg( in, now );
			if( doc == 0 )
				res << QString( "%1: the spectrum \"%2\" added in POCA" ).arg( in, now );
			else if( now != QString::fromUtf8( doc->file.name ) )
				res << QString( "%1: the new name \"%2\" of the spectrum \"%3\" (the POKY files keep the old one)" )
					.arg( in, now, QString::fromUtf8( doc->file.name ) );
		}

		int tags = 0, colors = 0, guesses = 0, sizes = 0, aliases = 0, notes = 0, models = 0;
		for( Project::PeakListMap::const_iterator l = pro->getPeakLists().begin(); l != pro->getPeakLists().end(); ++l )
		{
			const Doc* doc = 0;
			foreach( const Doc& d, d_docs )
				if( d.project == name && d.list == (*l).first )
					doc = &d;
			const QString listName = QString::fromUtf8( (*l).second->getName().data() );
			if( doc == 0 )
			{
				res << QString( "%1: the peak list \"%2\" with its peaks" ).arg( in, listName );
				continue;
			}
			if( fieldCount( (*l).second ) > 0 )
				res << QString( "%1: attributes or comments of the peak list \"%2\"" ).arg( in, listName );
			if( listName != QString::fromUtf8( doc->file.name ) )
				res << QString( "%1: the new name \"%2\" of a peak list" ).arg( in, listName );
			models += int( (*l).second->getModels().size() ) - int( (*l).second->getModels().count( 0 ) ); // 0: the default
			const PeakList::Peaks& peaks = (*l).second->getPeaks();
			for( PeakList::Peaks::const_iterator k = peaks.begin(); k != peaks.end(); ++k )
			{
				const Spec::Peak* peak = (*k).second;
				tags += !peak->getTag().isNull();
				colors += peak->getColor() != 0;
				guesses += !peak->getGuesses().empty();
				notes += fieldCount( peak ) > 0;
				bool size = false, alias = false;
				const Spec::Peak::PositionMap& m = peak->getPositions();
				for( Spec::Peak::PositionMap::const_iterator q = m.begin(); q != m.end(); ++q )
				{
					size = size || (*q).second.d_amp != 0 || (*q).second.d_vol != 0;
					alias = alias || ( (*q).first != 0 && (*q).first != doc->spectrum );
				}
				sizes += size;
				aliases += alias;
			}
		}
		add( tags, "peak label(s) set in POCA" );
		add( colors, "peak color(s)" );
		add( guesses, "peak(s) with assignment guesses" );
		add( sizes, "peak(s) with an amplitude or volume" );
		add( aliases, "peak(s) with a separate position in another spectrum" );
		add( notes, "peak(s) with attributes or comments" );
		add( models, "peak model(s)" );

		SpinBase* sb = pro->getSpins();
		int unnamed = 0, shifts = 0, spinNotes = 0;
		for( SpinBase::SpinMap::const_iterator i = sb->getSpins().begin(); i != sb->getSpins().end(); ++i )
		{
			Spin* spin = (*i).second;
			unnamed += !nameOf( spin ).assigned();
			spinNotes += fieldCount( spin ) > 0;
			bool other = false;
			for( Spin::Shifts::const_iterator q = spin->getShifts().begin(); q != spin->getShifts().end(); ++q )
				other = other || ( (*q).first != 0 && (*q).first != spin->getHome() );
			shifts += other;
		}
		int seq = 0, resi = 0, cands = 0, types = 0, empty = 0, sysNotes = 0;
		for( SpinBase::SpinSystemMap::const_iterator i = sb->getSystems().begin(); i != sb->getSystems().end(); ++i )
		{
			SpinSystem* sys = (*i).second;
			seq += sys->getSucc() != 0;
			resi += sys->getAssig() != 0;
			cands += !sys->getCands().empty();
			types += sys->getSysType() != 0;
			Root::Any v;
			const bool poky = sys->getFieldValue( s_group, v ) && !v.isNull();
			empty += !poky && sys->getSpins().empty();
			sysNotes += fieldCount( sys ) > ( poky ? 1 : 0 );
		}
		add( sb->getLinks().size(), "spin link(s)" );
		add( seq, "sequential link(s) between spin systems" );
		add( resi, "residue assignment(s) of spin systems" );
		add( cands, "spin system(s) with candidate residue types" );
		add( types, "spin system type(s)" );
		add( unnamed, "spin(s) without a POKY group and atom name" );
		add( empty, "empty spin system(s)" );
		add( shifts, "spin(s) with shifts that differ between spectra" );
		add( spinNotes + sysNotes, "spin(s) or spin system(s) with attributes or comments" );
		add( pro->getSequence() ? int( pro->getSequence()->getResi().size() ) : 0, "residue(s) of a sequence" );
		add( pro->getSamples().size(), "sample(s)" );
		add( pro->getStructs().size(), "structure(s)" );
	}
	if( !d_rep->getScripts().empty() )
		res << QString( "%1 Lua script(s)" ).arg( d_rep->getScripts().size() );
	if( !d_rep->getBase()->getBase().empty() )
		res << QString( "%1 Lua record(s)" ).arg( d_rep->getBase()->getBase().size() );
	return res;
}

//////////////////////////////////////////////////////////////////////////////
// Save As

bool Session::saveAs( const QString& folder, QStringList& notes, Confirm confirm, void* context )
{
	if( folder.isEmpty() )
		throw Error( "No folder chosen" );
	return save( folder, notes, confirm, context );
}

bool Session::saveInPlace( QStringList& notes, Confirm confirm, void* context )
{
	if( !d_readOnly.isEmpty() )
		throw Error( QString( "%1. Use Save As into a new folder." ).arg( d_readOnly ) );
	return save( QString(), notes, confirm, context );
}

bool Session::save( const QString& folder, QStringList& notes, Confirm confirm, void* context )
{
	Repository* rep = d_rep;
	const bool inPlace = folder.isEmpty();

	// The sources must be what was read.
	if( readAll( d_projPath ) != d_projBytes )
		throw Error( QString( "%1 changed on disk since it was opened. Open it again." ).arg( d_projPath ) );
	foreach( const Doc& d, d_docs )
		if( readAll( d.path ) != d.bytes )
			throw Error( QString( "%1 changed on disk since it was opened. Open the project again." ).arg( d.path ) );

	const QFileInfo target( folder );
	QString dest;
	if( !inPlace )
	{
		// The target must be a new or empty folder outside the source project.
		const QString parent = QFileInfo( target.absolutePath() ).canonicalFilePath();
		if( parent.isEmpty() )
			throw Error( QString( "%1 does not exist" ).arg( target.absolutePath() ) );
		dest = target.exists() ? target.canonicalFilePath() : parent + "/" + target.fileName();
		if( target.exists() && ( !target.isDir() ||
			!QDir( dest ).entryList( QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot )
				.filter( QRegularExpression( "^(?!\\.DS_Store$)" ) ).isEmpty() ) )
			throw Error( "Choose an empty folder. POCA never writes over an existing POKY project." );
		QStringList sources;
		sources << QFileInfo( d_projPath ).path();
		foreach( const Doc& d, d_docs )
			sources << QFileInfo( d.path ).path() << QFileInfo( d.data ).path();
		foreach( const QString& src, sources )
			if( dest == src || dest.startsWith( src + "/" ) )
				throw Error( "Choose a folder outside the folders of the open project." );
	}

	ProjFile proj = d_proj;
	QList<SaveFile> files;
	foreach( const Doc& d, d_docs )
		files.append( d.file );

	QStringList problems, questions;
	QList<QList<Root::Index> > newIds;	// POCA ids in the order of the written file
	QMap<Key,QVector<double> > freqs;	// all frequencies after the edit
	QSet<Key> changed;

	for( int n = 0; n < d_docs.size(); n++ )
	{
		const Doc& d = d_docs[n];
		SaveFile& f = files[n];
		const QByteArray mol = f.molecule, cond = f.condition;
		QList<Root::Index> ids;
		auto touch = [&]( const QVector<Assign>& rs )
		{
			foreach( const Assign& a, rs )
				if( a.assigned() )
					changed.insert( makeKey( mol, cond, a ) );
		};
		auto count = [&]( const QVector<Assign>& rs, const QVector<double>& fq )
		{
			for( int i = 0; i < rs.size(); i++ )
				if( rs[i].assigned() )
					freqs[ makeKey( mol, cond, rs[i] ) ].append( fq[i] );
		};
		if( d.list == 0 )
		{
			foreach( const Poky::Peak& p, d.file.peaks )
				count( p.rs, p.fq.isEmpty() ? p.pos : p.fq );
			newIds.append( ids );
			continue;
		}
		Project* pro = findProject( rep, d.project );
		SpectrumPeer* peer = pro ? pro->getSpec( d.spectrum ) : 0;
		PeakList* pl = pro ? findList( pro, d.list ) : 0;
		const QString spec = QString::fromUtf8( d.file.name );
		if( peer == 0 || pl == 0 )
			throw Error( QString( "The spectrum or the peak list of %1 was removed in POCA. "
				"Removing them cannot be written to POKY." ).arg( spec ) );
		for( Dimension i = 0; i < f.dim; i++ )
			if( std::fabs( peer->getOffset( i ) - d.file.shift[i] ) > 1e-5 )
				problems << QString( "%1 was calibrated in POCA. Writing a new referencing is not supported." ).arg( spec );
		const PeakList::Peaks& peaks = pl->getPeaks();

		// The POKY name of one axis of a POCA peak.
		auto axisName = [&]( Spec::Peak* peak, int i, const QString& where ) -> Assign
		{
			const Root::Index id = peak->getAssig()[i];
			if( id == 0 )
				return Assign();
			Spin* spin = pro->getSpins()->getSpin( id );
			const Assign a = nameOf( spin );
			if( spin == 0 )
				problems << QString( "%1: spin %2 was removed. Assign another resonance or remove the assignment." )
					.arg( where ).arg( id );
			else if( !a.assigned() )
				problems << QString( "%1: spin %2 has no POKY group and atom name (an anonymous or relative spin). "
					"Assign a named resonance or remove the assignment." ).arg( where ).arg( id );
			else if( spin->getAtom() != peer->getColor( i ) && spin->getAtom() != AtomType() )
				problems << QString( "%1: %2 %3 is not a %4 nucleus." ).arg( where,
					QString::fromLatin1( a.group ), QString::fromLatin1( a.atom ), peer->getColor( i ).getIsoLabel() );
			return a;
		};
		auto safeName = [&]( const Assign& a )
		{
			if( a.group.contains( '|' ) || a.atom.contains( '|' ) || a.group.isEmpty() || a.atom.isEmpty() )
				problems << QString( "The name \"%1 %2\" cannot be written to POKY." )
					.arg( QString::fromLatin1( a.group ), QString::fromLatin1( a.atom ) );
		};

		int maxId = -1;
		QByteArray color = "color 0 2 0 white";
		foreach( const Poky::Peak& p, d.file.peaks )
			maxId = qMax( maxId, p.id );

		QSet<Root::Index> known;
		for( int k = 0; k < d.file.peaks.size(); k++ )
		{
			const Poky::Peak& base = d.file.peaks[k];
			const Root::Index pid = d.ids[k];
			known.insert( pid );
			const QString where = QString::fromLatin1( describe( d.file.name, base.pos, base.rs ) );
			PeakList::Peaks::const_iterator it = peaks.find( pid );
			if( it == peaks.end() )
			{
				if( !base.unknown.isEmpty() )
					problems << QString( "%1 was deleted, but carries data POCA does not understand (%2)." )
						.arg( where, QString::fromLatin1( base.unknown ) );
				questions << "Delete the peak " + where + " with its labels.";
				touch( base.rs );
				for( int l = base.begin; l < base.end; l++ )
					f.text.remove( l );
				continue;
			}
			ids.append( pid );
			Spec::Peak* peak = (*it).second;
			const PeakPos now = pl->getPos( peak, peer );
			QVector<double> pos = base.pos, fq = base.fq.isEmpty() ? base.pos : base.fq;
			bool moved = false;
			for( int i = 0; i < f.dim; i++ )
				moved = moved || std::fabs( now[i] - base.pos[i] ) > s_same;
			if( moved )
			{
				for( int i = 0; i < f.dim; i++ )
				{
					pos[i] = now[i];
					fq[i] = now[i] + ( base.freq( i ) - base.pos[i] );
				}
				f.text.replace( base.posLine, "pos " + ppmList( pos ) );
				if( base.fqLine >= 0 )
					f.text.replace( base.fqLine, "fq " + ppmList( fq ) );
				if( !base.fitLines.isEmpty() )
				{
					questions << where + " moved. Its height, line width and integral belong to the old "
						"position and are removed.";
					foreach( int l, base.fitLines )
						f.text.remove( l );
				}
			}
			QVector<Assign> rs = base.rs;
			bool reassigned = false;
			for( int i = 0; i < f.dim; i++ )
			{
				const Root::Index was = base.rs[i].assigned() ?
					d_spins.value( makeKey( mol, cond, base.rs[i] ) ) : 0;
				const Root::Index id = peak->getAssig()[i];
				if( id == was && ( id == 0 || nameOf( pro->getSpins()->getSpin( id ) ) == base.rs[i] ) )
					continue;
				const Assign a = axisName( peak, i, where );
				if( a != base.rs[i] && ( a.assigned() || base.rs[i].assigned() ) )
				{
					rs[i] = a;
					safeName( a );
					reassigned = true;
				}
			}
			if( reassigned )
			{
				touch( base.rs );
				touch( rs );
				bool none = true;
				foreach( const Assign& a, rs )
					none = none && a.group == "?" && a.atom == "?";
				if( base.rsLine < 0 )
				{
					if( !none )
						f.text.insertBefore( base.attrEnd, rsLine( rs ) );
				}else if( none )
					f.text.remove( base.rsLine );
				else
					f.text.replace( base.rsLine, rsLine( rs ) );
			}else if( moved )
				touch( rs );
			count( rs, fq );

			auto unassigned = []( const QVector<Assign>& v )
				{ return std::none_of( v.begin(), v.end(), []( const Assign& a ) { return a.assigned(); } ); };
			if( base.labels.isEmpty() && unassigned( base.rs ) && !unassigned( rs ) )
			{
				// Inside the brackets of the peak, if it already has nested objects.
				const bool nested = base.attrEnd < base.end && f.text.line( base.attrEnd ) == "[";
				QList<QByteArray> block = labelBlock( pos, rs );
				if( nested )
					block = block.mid( 1, block.size() - 2 );
				foreach( const QByteArray& l, block )
					f.text.insertBefore( nested ? base.attrEnd + 1 : base.attrEnd, l );
			}

			foreach( const Label& lb, base.labels )
			{
				if( reassigned && lb.textLine >= 0 )
				{
					if( f.text.line( lb.textLine ) == "label " + autoLabel( base.rs ) )
						f.text.replace( lb.textLine, "label " + autoLabel( rs ) );
					else
						notes << QString( "%1: its label text was written by hand and is kept." ).arg( where );
				}
				if( !moved )
					continue;
				if( lb.posLine >= 0 )
					f.text.replace( lb.posLine, "pos " + ppmList( pos ) );
				if( lb.xyLine >= 0 )
				{
					// Where the label sits, once for each pair of axes.
					const QList<QByteArray> w = f.text.line( lb.xyLine ).simplified().split( ' ' );
					const QList<QPair<int,int> > pairs = axisPairs( f.dim );
					QByteArray out = "xy";
					for( int j = 1; j < w.size(); j++ )
					{
						const QList<QByteArray> c = w[j].split( ',' );
						if( w.size() != pairs.size() + 1 || c.size() != 2 )
							throw Error( QString( "%1: cannot move the label of %2" ).arg( spec, where ) );
						const int x = pairs[j-1].first, y = pairs[j-1].second;
						QVector<double> v;
						v << c[0].toDouble() + pos[x] - base.pos[x]
							<< c[1].toDouble() + pos[y] - base.pos[y];
						out += " " + ppmList( v, ',' );
					}
					f.text.replace( lb.xyLine, out );
				}
			}
		}

		// New peaks
		for( PeakList::Peaks::const_iterator it = peaks.begin(); it != peaks.end(); ++it )
		{
			if( known.contains( (*it).first ) )
				continue;
			Spec::Peak* peak = (*it).second;
			const PeakPos now = pl->getPos( peak, peer );
			QVector<double> pos;
			for( int i = 0; i < f.dim; i++ )
				pos << now[i];
			const QString where = QString( "%1 new peak %2" ).arg( spec, QString::fromLatin1( ppmList( pos, ',' ) ) );
			QVector<Assign> rs;
			bool any = false;
			for( int i = 0; i < f.dim; i++ )
			{
				rs.append( axisName( peak, i, where ) );
				if( rs[i].assigned() )
				{
					safeName( rs[i] );
					any = true;
				}
			}
			if( f.ornamentEnd < 0 )
				throw Error( QString( "%1 has no ornament section to add peaks to." ).arg( spec ) );
			QList<QByteArray> block;
			block << "type peak" << color << "flags 0 0 0 0";
			if( maxId >= 0 || d.file.peaks.isEmpty() )
				block << "id " + QByteArray::number( ++maxId );
			block << "pos " + ppmList( pos );
			if( any )
				block << rsLine( rs ) << labelBlock( pos, rs );
			foreach( const QByteArray& l, block )
				f.text.insertBefore( f.ornamentEnd, l );
			ids.append( (*it).first );
			touch( rs );
			count( rs, pos );
		}
		newIds.append( ids );
	}

	// Resonances
	QMap<Key,double> write;
	foreach( const Key& key, d_spins.keys() )
	{
		const QList<QByteArray> part = key.split( '\t' );
		Project* pro = findProject( rep, projectName( part[0], part[1] ) );
		Spin* spin = pro ? pro->getSpins()->getSpin( d_spins[key] ) : 0;
		const Condition* c = d_proj.find( part[0], part[1] );
		if( c == 0 )
			continue;
		if( spin == 0 || nameOf( spin ) != keyAssign( key ) )
		{
			const Assign gone = keyAssign( key );
			foreach( const Resonance& r, c->resonances )
				if( pro && Assign( r.group, r.atom ) == gone && findSpin( pro->getSpins(), r.group, r.atom ) == 0 )
					questions << QString( "The resonance %1 was removed or renamed in POCA. POCA does not remove "
						"resonances from a POKY project: it stays in the new one." )
						.arg( QString::fromLatin1( keyName( key ) ) );
			continue;
		}
		foreach( const Resonance& r, c->resonances )
		{
			if( makeKey( part[0], part[1], Assign( r.group, r.atom ) ) != key ||
				samePpm( spin->getShift(), r.ppm ) )
				continue;
			// The shift was edited in POCA.
			if( freqs.value( key ).isEmpty() )
				write[key] = spin->getShift();
			else
			{
				double mean = 0;
				foreach( double v, freqs[key] )
					mean += v / freqs[key].size();
				if( std::fabs( mean - spin->getShift() ) > 0.005 )
					problems << QString( "The shift of %1 was set to %2, but its peaks average %3. "
						"POKY uses the peaks: move them or undo the shift." )
						.arg( QString::fromLatin1( keyName( key ) ) ).arg( spin->getShift(), 0, 'f', 3 ).arg( mean, 0, 'f', 3 );
				else
				{
					changed.insert( key );
					if( !samePpm( spin->getShift(), mean ) )
						questions << QString( "The shift of %1 was set to %2 in POCA. POKY takes the average of its "
							"peaks, %3: that is written, and your value is not kept, not even in the sidecar." )
							.arg( QString::fromLatin1( keyName( key ) ) ).arg( spin->getShift(), 0, 'g', 6 )
							.arg( mean, 0, 'g', 6 );
				}
			}
		}
	}
	foreach( const Key& key, changed )
	{
		const QVector<double> v = freqs.value( key );
		if( v.isEmpty() )
			continue; // POKY keeps a resonance without peaks
		double mean = 0;
		foreach( double x, v )
			mean += x / v.size();
		write[key] = mean;
	}
	// A resonance named in POCA that no peak uses yet.
	foreach( const Condition& c, d_proj.conditions )
	{
		Project* pro = findProject( rep, projectName( c.molecule, c.name ) );
		if( pro == 0 || c.resonanceEnd < 0 )
			continue;
		QSet<Key> listed;
		foreach( const Resonance& r, c.resonances )
			listed.insert( makeKey( c.molecule, c.name, Assign( r.group, r.atom ) ) );
		const SpinBase::SpinMap& spins = pro->getSpins()->getSpins();
		for( SpinBase::SpinMap::const_iterator i = spins.begin(); i != spins.end(); ++i )
		{
			const Assign a = nameOf( (*i).second );
			if( !a.assigned() )
				continue;
			const Key key = makeKey( c.molecule, c.name, a );
			// Spins that came from the file or were written before are in d_spins.
			if( !listed.contains( key ) && !d_spins.contains( key ) && !write.contains( key ) )
			{
				bool ascii = !a.group.contains( '|' ) && !a.atom.contains( '|' );
				foreach( char ch, a.group + a.atom )
					ascii = ascii && uchar( ch ) >= 32 && uchar( ch ) <= 126;
				if( ascii )
					write[key] = (*i).second->getShift();
				else
					problems << QString( "The name \"%1 %2\" cannot be written to POKY." )
						.arg( QString::fromUtf8( a.group ), QString::fromUtf8( a.atom ) );
			}
		}
	}
	for( QMap<Key,double>::const_iterator w = write.begin(); w != write.end(); ++w )
	{
		const QList<QByteArray> part = w.key().split( '\t' );
		const Condition* c = d_proj.find( part[0], part[1] );
		if( c == 0 || c->resonanceEnd < 0 )
		{
			problems << QString( "The project has no resonance list for %1." )
				.arg( QString::fromUtf8( projectName( part[0], part[1] ) ) );
			continue;
		}
		bool found = false, column = c->resonances.isEmpty();
		foreach( const Resonance& r, c->resonances )
		{
			column = column || !r.nucleus.isEmpty();
			if( r.group != part[2] || r.atom != part[3] )
				continue;
			found = true;
			if( std::fabs( r.ppm - w.value() ) > 5e-6 )
				proj.text.replace( r.line, setResonancePpm( proj.text.line( r.line ), w.value() ) );
		}
		if( !found )
		{
			Resonance r;
			r.group = part[2];
			r.atom = part[3];
			r.ppm = w.value();
			Project* pro = findProject( rep, projectName( part[0], part[1] ) );
			const SpinBase::SpinMap& spins = pro->getSpins()->getSpins();
			for( SpinBase::SpinMap::const_iterator i = spins.begin(); i != spins.end(); ++i )
				if( nameOf( (*i).second ) == Assign( r.group, r.atom ) && (*i).second->getAtom() != AtomType() )
					r.nucleus = (*i).second->getAtom().getIsoLabel();
			proj.text.insertBefore( c->resonanceEnd, resonanceLine( r, column ) );
		}
	}

	// Two spins with one name cannot both be written.
	for( Repository::ProjectMap::const_iterator p = rep->getProjects().begin(); p != rep->getProjects().end(); ++p )
	{
		Project* pro = (*p).second;
		QMap<QByteArray,Root::Index> names;
		const SpinBase::SpinMap& spins = pro->getSpins()->getSpins();
		for( SpinBase::SpinMap::const_iterator i = spins.begin(); i != spins.end(); ++i )
		{
			const Assign a = nameOf( (*i).second );
			if( !a.assigned() )
				continue;
			const QByteArray k = a.group + " " + a.atom;
			if( names.contains( k ) )
				problems << QString( "Spins %1 and %2 are both called %3; POKY has one resonance per name." )
					.arg( names[k] ).arg( (*i).first ).arg( QString::fromLatin1( k ) );
			names[k] = (*i).first;
		}
	}
	const QStringList only = pocaOnly();
	if( !only.isEmpty() )
		questions << QString( "NOT written into the POKY files. Only the POCA sidecar (%1.poca) keeps:\n- " )
			.arg( QFileInfo( d_projPath ).completeBaseName() ) + only.join( "\n- " );
	if( !problems.isEmpty() )
	{
		problems.removeDuplicates();
		throw Error( "Nothing was saved.\n\n" + problems.join( "\n\n" ) );
	}

	// Paths. Data stays where it is; the new files point to it.
	const QString projName = QFileInfo( d_projPath ).fileName();
	QStringList saveNames;
	for( int n = 0; n < d_docs.size(); n++ )
	{
		const QString name = QFileInfo( d_docs[n].path ).fileName();
		if( saveNames.contains( name, Qt::CaseInsensitive ) )
			throw Error( QString( "Two save files of the project are called %1." ).arg( name ) );
		saveNames << name;
		if( inPlace )
			continue;
		SaveFile& f = files[n];
		const QByteArray rel = QDir( dest + "/Save" ).relativeFilePath( d_docs[n].data ).toUtf8();
		f.text.replace( f.pathLine, "pathname " + rel );
		if( f.absPathLine >= 0 )
			f.text.replace( f.absPathLine, "abspathname " + d_docs[n].data.toUtf8() );
		proj.text.replace( proj.saves[n].first, "../Save/" + name.toUtf8() );
	}
	// Any other line naming a file next to the source would break: stop.
	auto otherPaths = [&]( const Text& text, const QString& file, const QSet<int>& own )
	{
		for( int i = 0; i < text.count(); i++ )
		{
			if( own.contains( i ) )
				continue;
			foreach( const QByteArray& w, text.line( i ).simplified().split( ' ' ) )
				if( w.contains( '/' ) || w.contains( '\\' ) )
				{
					const QString path = resolve( QFileInfo( file ).path(), w );
					if( !path.isEmpty() && path != "/" )
						throw Error( QString( "%1, line %2 refers to another file (%3). POCA cannot carry it "
							"to a new folder." ).arg( file ).arg( i + 1 ).arg( QString::fromUtf8( w ) ) );
				}
		}
	};
	QSet<int> own;
	for( int n = 0; n < d_proj.saves.size(); n++ )
		own.insert( d_proj.saves[n].first );
	if( !inPlace )
	{
		otherPaths( d_proj.text, d_projPath, own );
		foreach( const Doc& d, d_docs )
			otherPaths( d.file.text, d.path, QSet<int>() << d.file.pathLine << d.file.absPathLine );
	}

	if( !questions.isEmpty() )
	{
		questions.removeDuplicates();
		if( !confirm( context, inPlace ? "Save POKY Project" : "Save As POKY Project", questions ) )
			return false;
	}

	// New folder: write beside the target, check, then put in place in one step.
	// In place: everything is built first and written as one generation.
	QScopedPointer<QTemporaryDir> tmp;
	QString base, side;
	if( inPlace )
		side = sidecarOf( d_projPath );
	else
	{
		tmp.reset( new QTemporaryDir( dest + ".poca-tmp-XXXXXX" ) );
		if( !tmp->isValid() )
			throw Error( QString( "Cannot create a folder next to %1" ).arg( dest ) );
		base = tmp->path();
		side = sidecarOf( base + "/Projects/" + projName );
		QDir().mkpath( base + "/Save" );
		QDir().mkpath( side );
		writeAll( base + "/Projects/" + projName, proj.text.render() );
	}
	// Written files are read again before they count.
	auto written = [&]( const QString& path, const QByteArray& bytes )
	{
		writeAll( path, bytes );
		if( readAll( path ) != bytes )
			throw Error( QString( "Check failed: %1 does not read back as written. Nothing was saved." ).arg( path ) );
	};
	QList<Doc> docs = d_docs;
	ProjFile check;
	check.parse( proj.text.render() );
	QJsonArray saves;
	for( int n = 0; n < docs.size(); n++ )
	{
		Doc& d = docs[n];
		d.bytes = files[n].text.render();
		d.file.parse( d.bytes );
		if( !inPlace )
		{
			d.path = dest + "/Save/" + saveNames[n];
			written( base + "/Save/" + saveNames[n], d.bytes );
		}
		if( d.list == 0 )
			continue;
		if( d.file.peaks.size() != newIds[n].size() )
			throw Error( QString( "Check failed: %1 would hold %2 peaks instead of %3. Nothing was saved." )
				.arg( saveNames[n] ).arg( d.file.peaks.size() ).arg( newIds[n].size() ) );
		d.ids = newIds[n].toVector();
		QJsonArray peaks;
		for( int k = 0; k < d.file.peaks.size(); k++ )
		{
			QJsonObject o;
			o["id"] = int( d.ids[k] );
			QJsonArray pos;
			foreach( double v, d.file.peaks[k].pos )
				pos.append( v );
			o["pos"] = pos;
			o["rs"] = QString::fromLatin1( rsLine( d.file.peaks[k].rs ) );
			peaks.append( o );
		}
		QJsonObject o;
		o["file"] = saveNames[n];
		o["name"] = QString::fromUtf8( d.file.name );
		o["project"] = QString::fromUtf8( d.project );
		o["spectrum"] = int( d.spectrum );
		o["list"] = int( d.list );
		o["peaks"] = peaks;
		saves.append( o );
	}
	// Spins of new resonances
	QMap<Key,Root::Index> spins = d_spins;
	foreach( const Key& key, write.keys() )
	{
		const QList<QByteArray> part = key.split( '\t' );
		Project* pro = findProject( rep, projectName( part[0], part[1] ) );
		const SpinBase::SpinMap& m = pro->getSpins()->getSpins();
		for( SpinBase::SpinMap::const_iterator i = m.begin(); i != m.end(); ++i )
			if( nameOf( (*i).second ) == keyAssign( key ) )
			{
				spins[key] = (*i).first;
				pro->getSpins()->setShift( (*i).second, write[key] );
			}
	}
	QJsonObject spinObj;
	foreach( const Key& key, spins.keys() )
		spinObj[ QString::fromUtf8( key ) ] = int( spins[key] );
	QJsonObject map;
	map["version"] = 1;
	map["saves"] = saves;
	map["spins"] = spinObj;
	map["check"] = digestOf( map );
	const QByteArray mapBytes = QJsonDocument( map ).toJson();
	const QByteArray projBytes = proj.text.render();
	const QByteArray creator = AidaApplication::s_appName;

	if( inPlace )
	{
		const bool hadSidecar = QFileInfo::exists( side );
		if( !QDir().mkpath( side ) )
			throw Error( QString( "Cannot create %1. Nothing was saved." ).arg( side ) );
		const QByteArray repPath = rep->getFilePath();
		QByteArray work;
		try
		{
			// In the folder of work.cara, so that relative paths in it come out right.
			// A name of its own: a file that has a name like it stays.
			QTemporaryFile temp( side + "/work.cara.poca-tmp-XXXXXX" );
			if( !temp.open() )
				throw Error( QString( "Cannot create a file in %1. Nothing was saved." ).arg( side ) );
			temp.close();
			rep->saveToFile( temp.fileName().toUtf8().constData(), creator.constData() );
			work = readAll( temp.fileName() );

			auto parseSave = []( const QByteArray& b ) { SaveFile f; f.parse( b ); };
			auto parseMap = []( const QByteArray& b )
			{
				const QJsonObject m = QJsonDocument::fromJson( b ).object();
				if( m.value( "check" ).toString() != digestOf( m ) )
					throw Error( "Check failed: map.json. Nothing was saved." );
			};
			auto parseProj = []( const QByteArray& b ) { ProjFile f; f.parse( b ); };
			QList<Change> changes, same;
			auto add = [&]( const QString& path, bool existed, const QByteArray& before,
				const QByteArray& after, std::function<void( const QByteArray& )> check )
			{
				Change c;
				c.path = path;
				c.existed = existed;
				c.before = before;
				c.after = after;
				c.check = check;
				( existed && before == after ? same : changes ).append( c );
			};
			// Save files, then the sidecar, the project last.
			for( int n = 0; n < docs.size(); n++ )
				add( docs[n].path, true, d_docs[n].bytes, docs[n].bytes, parseSave );
			const QString workPath = side + "/work.cara", mapPath = side + "/map.json";
			add( workPath, d_side.contains( workPath ), d_side.value( workPath ), work, nullptr );
			add( mapPath, d_side.contains( mapPath ), d_side.value( mapPath ), mapBytes, parseMap );
			add( d_projPath, true, d_projBytes, projBytes, parseProj );
			writeGeneration( d_projPath, changes, same );
		}catch( ... )
		{
			rep->setFilePath( repPath.constData() );
			rep->touch();
			if( !hadSidecar )
				QDir().rmdir( side ); // only if nothing was left in it
			throw;
		}
		rep->setFilePath( QString( side + "/work.cara" ).toUtf8().constData() );
		d_side[side + "/work.cara"] = work;
		d_side[side + "/map.json"] = mapBytes;
		d_projBytes = projBytes;
		d_proj.parse( d_projBytes );
		d_docs = docs;
		d_spins = spins;
		return true;
	}

	written( side + "/map.json", mapBytes );
	rep->saveToFile( QString( side + "/work.cara" ).toUtf8().constData(), creator.constData() );

	// The sources must still be what was read.
	if( readAll( d_projPath ) != d_projBytes )
		throw Error( QString( "%1 changed on disk while saving. Nothing was saved." ).arg( d_projPath ) );
	foreach( const Doc& d, d_docs )
		if( readAll( d.path ) != d.bytes )
			throw Error( QString( "%1 changed on disk while saving. Nothing was saved." ).arg( d.path ) );

	if( QFileInfo::exists( dest ) )
	{
		QFile::remove( dest + "/.DS_Store" );
		if( !QDir().rmdir( dest ) )
			throw Error( QString( "%1 is not empty any more. Nothing was saved." ).arg( dest ) );
	}
	if( !QDir().rename( base, dest ) )
		throw Error( QString( "Cannot create %1. Nothing was saved." ).arg( dest ) );
	tmp->setAutoRemove( false );

	// Continue with the new project.
	d_projPath = dest + "/Projects/" + projName;
	d_projBytes = projBytes;
	d_proj.parse( d_projBytes );
	d_docs = docs;
	d_spins = spins;
	// The new files are the open ones now.
	d_locks.clear();
	d_readOnly.clear();
	prepare( d_projPath );
	foreach( const Doc& d, d_docs )
	{
		prepare( d.path );
		if( !currentPoky( d.file.text, "save" ) )
			d_readOnly = QString( "%1 was not written by POKY 0.1" ).arg( d.path );
	}
	if( !currentPoky( d_proj.text, "project" ) )
		d_readOnly = QString( "%1 was not written by POKY 0.1" ).arg( d_projPath );
	// Writing again records the final place of the sidecar.
	const QString newSide = sidecarOf( d_projPath );
	rep->saveToFile( QString( newSide + "/work.cara" ).toUtf8().constData(), creator.constData() );
	d_side.clear();
	d_side[newSide + "/work.cara"] = readAll( newSide + "/work.cara" );
	d_side[newSide + "/map.json"] = mapBytes;
	return true;
}
