// POCA Copyright (c) 2026, The Regents of The University of Colorado
#ifndef GUI_SCREENFIT_H
#define GUI_SCREENFIT_H

/* This file is part of POCA, under the GNU General Public License version 2
 * or (at your option) any later version. */

#include <QObject>

namespace Gui
{
	// Keeps every window on a small screen (1366x768). Installed once on the
	// application. Each window is fitted when it is first shown; the content of
	// a dialog is put into a scroll area, so the dialog can be shrunk, and the
	// button row at its bottom stays outside and visible.
	//
	// For testing on a large screen: POCA_SCREEN=1366x768 sets the limit and
	// POCA_FIT_LOG=<file> records the geometry of each window shown.
	class ScreenFit : public QObject
	{
	public:
		static void install();
		bool eventFilter( QObject*, QEvent* ) override;
	private:
		explicit ScreenFit( QObject* parent ):QObject(parent) {}
	};
}

#endif
