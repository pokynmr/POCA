# POCA

POCA is a modernization of CARA (Computer Aided Resonance Assignment) by
Rochus Keller, done by the POKY team. It is a Qt 6 application for analysing
NMR spectra and assigning resonances, built on the NAF (NMR Application
Framework) backend, which is included in this repository.

POCA is not affiliated with or endorsed by the original CARA authors.

## Working with POKY projects

POCA reads and writes POKY project files:

- **File > Open POKY Project** opens a `.proj` file with its `.save` files
  and UCSF spectra.
- **File > Save POKY Project** writes changes back over the opened `.proj`
  and `.save` files, under a shared file-lock and recovery protocol with
  POKY. See [`docs/lock-protocol.md`](docs/lock-protocol.md).
- **File > Save As POKY Project** writes a project into an empty folder.
- **File > Export to POKY** exports a POCA project as a folder that POKY
  imports as a new project, using `scripts/PocaToPoky.lua`.

POKY projects are supported for 2D and 3D spectra; see
[`docs/poky-format.md`](docs/poky-format.md) for the file facts POCA relies
on. POCA projects are stored in `.cara` files.

## Known issues

- In older CARA and POCA `.cara` projects, peaks and spins picked on UCSF,
  NMRPipe or Bruker spectra can sit half a point below the data in ppm.
  POCA does not detect or migrate these shifts. To restore alignment,
  lower each affected axis calibration by half its point spacing.
- POCA preserves the sign of 2D NMRPipe data. CARA negated it, so positive
  and negative contour colours swap.
- **Export to POKY** requires unique residue numbers within a single chain.
  It skips 1D spectra and omits peak colours, amplitudes, volumes and
  assignment guesses.
- Plain-text exports that use Latin-1, including peak tables, replace
  characters outside Latin-1 with `?`.

## Building

The original Qt 6.9.3 port was tested on arm64 macOS. Linux and Windows
were not tried then. A later x86-64 Linux build ran automated tests under
Xvfb. Windows remains untested, and non-ASCII paths are expected to fail
there. No binaries or installers are provided.

Use qmake and Qt 6 (Widgets, PrintSupport and Svg). Keep `CARA/` and
`NAF/` side by side.

On macOS, with Qt 6 installed (for example at `~/Qt/6.9.3/macos`):

```sh
mkdir -p /tmp/poca-build && cd /tmp/poca-build
~/Qt/6.9.3/macos/bin/qmake <repo>/CARA/Cara2.pro CONFIG+=sdk_no_version_check
make -j4
open tmp/POCA.app
```

## Layout

| Directory | Content |
|-----------|---------|
| `CARA/`   | Application; `CARA/Cara2.pro` is the qmake project |
| `NAF/`    | NMR Application Framework, CARA's backend |
| `docs/`   | POKY project file format and lock/recovery protocol |
| `scripts/` | `PocaToPoky.lua`, the POKY export script |
| `tests/`  | Non-GUI and offscreen tests for encoding, POKY projects and export |

`NAF/Lua/` holds Lua 5.1.5 and `NAF/Newmat/` Newmat 10, both as modified
for CARA.

## License

POCA modifications Copyright (c) 2026, The Regents of The University of
Colorado. CARA Copyright (c) 2000-2020 Rochus Keller and others.

POCA is distributed under the GNU General Public License version 3
(`LICENSE`). Upstream copyright and licence notices are kept in each file.
Origins and third-party licences are listed in [`NOTICE`](NOTICE).

Exceptions to GPL-3.0:

- Code adopted from Sparky in `NAF/Spec/FelixSpectrum.cpp`,
  `PipeSpectrum.cpp`, `UcsfSpectrum.cpp` and `VarianSpectrum.cpp` is under
  Sparky's terms, not the GPL; see "Code from Sparky" in `NOTICE`.
- A few files are under the GNU LGPL 2.1 or later (`LICENSE.LGPL-2.1`).
- `NAF/Lua/` is under the MIT licence and `NAF/Newmat/` under its author's
  own permissive terms.

Sparky was originally developed by the UCSF Resource for Biocomputing,
Visualization, and Informatics under support by the NIH National Center for
Research Resources, grant P41-RR01081.
