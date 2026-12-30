// POCA Copyright (c) 2026, The Regents of The University of Colorado
#ifndef POCA_POKYPROJECT_H
#define POCA_POKYPROJECT_H

/* This file is part of POCA, under the GNU General Public License version 3.
 *
 * "Open POKY Project", "Save POKY Project" and "Save As POKY Project". A session
 * ties the objects of the open repository to the files they came from and holds
 * the locks of those files. See docs/lock-protocol.md.
 */

#include "PokyFile.h"
#include "PokyLock.h"
#include <Spec/Repository.h>
#include <Spec/SpinSystem.h>
#include <QStringList>

class AidaApplication;

namespace Poky
{
	// Spins that came from a POKY project are addressed as "Q4 HA".
	QByteArray spinName( Spec::Spin* ); // empty if the spin has no POKY name
	Spec::Spin* findSpin( Spec::SpinBase*, const QByteArray& group, const QByteArray& atom );
	Spec::Spin* createSpin( Spec::SpinBase*, const QByteArray& group, const QByteArray& atom,
		double ppm, const Spec::AtomType& );

	class Session
	{
	public:
		struct Shown
		{
			Root::Index spectrum, list;
			QByteArray project;
		};
		// Loads the project into a new repository. notes receives what the user
		// should know. Throws Error; the current repository stays in that case
		// unless the POCA sidecar itself turns out to be unusable.
		// confirm is called when POKY changed things that cannot be matched; a
		// false result aborts.
		typedef bool (*Confirm)( void* context, const QString& title, const QStringList& lines );
		static Session* open( AidaApplication*, const QString& proj, QStringList& notes,
			Confirm, void* context );

		// Writes the project into the empty (or new) folder. Returns false if the
		// user did not confirm. Throws Error.
		bool saveAs( const QString& folder, QStringList& notes, Confirm, void* context );

		// Updates the files of the project themselves. Throws Error if that is
		// not allowed (readOnlyReason) or a file changed since it was read.
		bool saveInPlace( QStringList& notes, Confirm, void* context );
		// Why the files may not be written over; empty if nothing forbids it.
		const QString& readOnlyReason() const { return d_readOnly; }

		Spec::Repository* repository() const { return d_rep; }
		const QString& projPath() const { return d_projPath; }
		QList<Shown> spectra() const;

	private:
		struct Doc
		{
			QString path;		// canonical path of the .save file
			QByteArray bytes;
			SaveFile file;
			QString data;		// canonical path of the spectrum file
			QByteArray project;	// name of the POCA project
			Root::Index spectrum = 0, list = 0; // 0: not shown in POCA (not 2D or 3D)
			QVector<Root::Index> ids;	// POCA peak id of each peak of the file
		};
		Session() {}
		// empty folder: in place
		bool save( const QString& folder, QStringList& notes, Confirm, void* context );
		// Locks a file and undoes an interrupted save of it, before it is read.
		void prepare( const QString& path );
		// What the repository holds that the POKY files do not get.
		QStringList pocaOnly() const;
		void readFiles( const QString& proj );

		Root::Ref<Spec::Repository> d_rep;
		QString d_projPath;
		QByteArray d_projBytes;
		ProjFile d_proj;
		QList<Doc> d_docs;
		QMap<QByteArray,Root::Index> d_spins; // molecule, condition, group, atom
		QMap<QString,QByteArray> d_side; // files of the sidecar as read or written
		QList<Lock::Ref> d_locks;
		QString d_readOnly;
	};
}

#endif
