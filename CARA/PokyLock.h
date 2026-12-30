// POCA Copyright (c) 2026, The Regents of The University of Colorado
#ifndef POCA_POKYLOCK_H
#define POCA_POKYLOCK_H

/* This file is part of POCA, under the GNU General Public License version 3.
 *
 * Locks, generation writes and recovery for POKY project files, as described in
 * docs/lock-protocol.md.
 */

#include <QByteArray>
#include <QList>
#include <QSharedPointer>
#include <QString>
#include <functional>

namespace Poky
{
	class Lock
	{
	public:
		typedef QSharedPointer<Lock> Ref;
		// The exclusive lock of the file at path (not the file itself). Null if
		// it cannot be had; why receives the reason. busy is set only if someone
		// else holds it; otherwise locking does not work there.
		static Ref acquire( const QString& path, QString* why = 0, bool* busy = 0 );
		~Lock();
		// False where a lock cannot be relied on, see the protocol.
		static bool localFileSystem( const QString& path );
	private:
		Lock( const QString& key ):d_key(key) {}
		QString d_key;
	};

	QByteArray sha256( const QByteArray& );

	struct Change
	{
		QString path;				// canonical, or of a file that does not exist yet
		bool existed = true;
		QByteArray before;			// the content that was read
		QByteArray after;
		// Parses the new content; throws Error.
		std::function<void( const QByteArray& )> check;
	};

	// Called at the named places of a write, for crash tests.
	extern void (*g_writeStep)( const char* );

	// Writes the changes as one generation of the project; proj is the path of the
	// .proj and must be the last change if it changes. The caller holds the lock
	// of every changed file and of proj. unchanged lists other files that were
	// read, with their content, to be checked as well. Throws Error.
	void writeGeneration( const QString& proj, const QList<Change>&,
		const QList<Change>& unchanged );

	// The recovery record that waits for the file at path, or empty. A pointer
	// whose record is gone does not count.
	QString pendingRecord( const QString& path );

	// Undoes an interrupted generation that touches the file at path. The caller
	// holds its lock. Returns false if there was nothing to do, throws Error if
	// the file must not be read.
	bool recover( const QString& path );
}

#endif
