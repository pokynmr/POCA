/*
 * Copyright 2000-2015 Rochus Keller <mailto:rkeller@nmr.ch>
 *
 * This file is part of CARA (Computer Aided Resonance Assignment,
 * see <http://cara.nmr.ch/>).
 *
 * CARA is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License (GPL) as
 * published by the Free Software Foundation, either version 2 of
 * the License, or (at your option) any later version.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef SPEC_SPINPOINTSPACE2_H
#define SPEC_SPINPOINTSPACE2_H

#include <Spec/SpinPointSpace.h>

namespace Spec
{
    class SpinPointSpace2 : public SpinPointSpace
    {
    public:
        SpinPointSpace2(SpinBase* spins, TypeBase* types, bool link = true, bool infer = true,
                        bool nulls = true, bool offs = true, bool pathsim = true):
            SpinPointSpace(spins, types, link, infer, nulls, offs, pathsim) {}
    protected:
        bool resolveFinalNoesy() const { return true; }
    };
}

#endif
