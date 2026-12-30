# POKY project and save files: the facts POCA relies on

This describes what POCA's "Open POKY Project" and "Save As POKY Project" read
and write. The facts come from the sample files of the example project that POKY ships
(Sparky 3.23 format) and from differences between files before and after
changes made in a running POKY. No POKY or Sparky source code, comment,
test or template was copied or translated for this project reader and
writer. Anything not listed here is kept as it was read.

Opening a project takes a lock on the `.proj` and each `.save` it lists, shared
with POKY, and leaves a `<file>.lock` beside each. File > Save POKY Project
updates the files in place under the rules of
[lock-protocol.md](lock-protocol.md), for files POKY 0.1 wrote.

## Project file (`.proj`)

Text, one item per line.

- First line `<sparky project file>` or `<sparky project file by poky!>`.
- `<savefiles>` ... `<end savefiles>`: one save file per line, relative to the
  folder of the project file.
- `<molecule>` holds `name X` and `<condition>` blocks; a condition holds
  `name Y` and `<resonances>` ... `<end resonances>`.
- A resonance is `|group|atom|  ppm` or `|group|atom|  ppm  nucleus`. A group
  name may contain commas (`R23,24`).

## Save file (`.save`)

- First line `<sparky save file>` or `<sparky save file by poky!>`.
- In `<spectrum>`: `molecule`, `condition`, `name`, `pathname` (relative to the
  folder of the save file), in newer files also `abspathname`, `dimension`,
  `shift` (one number per axis).
- Axes are in the order of the axes of the UCSF file (w1 first).
- Objects are between `<ornament>` and `<end ornament>`. Each starts with
  `type ...`; objects nested in it follow between lines `[` and `]`.

## Peak

```
type peak
color 0 2 0 white
flags 0 0 0 0
id 0
pos 4.166 8.598
fq 14.166 8.598
height 49736.978 49094.996
linewidth 17.296 11.981 fit
integral 9.9957e+05 ga ...
rs |Q4|HA| |L5|HN|
[
type label
...
]
```

- `pos`: ppm on the referenced axis, that is the UCSF ppm plus `shift`.
  Changing the shift in POKY moves `pos` and the resonances with it.
- `fq`: written for an aliased peak, the true frequency; `pos` is then the place
  in the spectrum.
- `rs`: group and atom per axis, `|?|?|` for an unassigned axis. A peak with no
  assignment at all has no `rs` line.
- `id`: POKY renumbers peaks from 1 when it saves. A peak without `id`,
  `height` or label is accepted, and so is one written by POCA with only
  `type`, `color`, `flags`, `id`, `pos` and `rs`.
- `note "..."` is a note on the peak. A note with line breaks is written with
  the breaks as they are, so it goes over several lines, and a quote in the text
  is doubled (`""`). Every line up to the closing quote belongs to the note,
  whatever it starts with; POCA keeps those lines unchanged.

## Label

Nested in the peak: `label <text>`, `pos` (the peak position) and
`xy a,b c,d ...` (where the text sits, one pair per ordered pair of axes, below).
The generated text is group and atom per axis joined by `-`, the group left out
when it repeats (`Q4HA-HN`, `A2N-CA-HN`), `?` for an unassigned axis (`?-L5CA-?`).
`xy` has one pair for every ordered pair of axes: `1,2 2,1` in a 2D spectrum,
`1,2 1,3 2,1 2,3 3,1 3,2` in a 3D spectrum. POKY does **not**
regenerate the text when it loads a file, so POCA rewrites a label that still
has the generated text when the assignment changes, and keeps any other text.

A new peak with an assignment, and a peak without a label that gets its first
assignment in POCA, get a label block at the peak (`color`, `flags`, `mode`,
`pos`, `label`, `xy`, as in the sample files).

## Resonances

When POKY saves, the ppm of an assigned resonance is the average of the
frequencies of its peaks. A name that only a peak's `rs` uses becomes a
resonance. POCA writes the same average for the resonances whose peaks it
changed and leaves the other lines alone. A shift typed in POCA that differs
from that average by 0.005 ppm or less is replaced by the average, after saying
so; a larger difference is refused. A resonance named in POCA without any peak
is added to the project.

## What POKY itself does not keep

A save by POKY rewrites the file: unknown lines, fit details (`gd`), integration
boxes and the old header are changed or dropped. POCA therefore keeps its own
state beside the project, not inside POKY's files.

## The POCA sidecar

`<project>.poca/` beside the new `.proj`:

- `work.cara`: the POCA repository (spin systems, links, candidates, spins
  without a POKY name, extra peak lists).
- `map.json`: which POCA peak, spectrum, peak list and spin belongs to what in
  the POKY files, with the position and assignment of each peak as saved. POCA
  uses them to recognise peaks after POKY has renumbered them.

On opening, the POKY files win for peaks, assignments and resonance ppm. If
peaks are both missing and new and cannot be matched, POCA asks before going on.
A spectrum renamed in POKY takes the new name; one renamed in POCA keeps it in
the sidecar.

Only Save POKY Project and Save As POKY Project write the sidecar. File > Save and Save As refuse any
path inside a folder whose name ends in `.poca`. (A Lua script that saves the
repository is not checked.) `map.json` carries a digest of its own content, so
one that was edited or damaged is refused. A sidecar without the digest is from
an older build; it is refused too, and the message says so.

## Damaged input

Refused with a message, nothing opened: a project or save file whose
`<name>` ... `<end name>` blocks do not close (a file cut off), a position,
shift, resonance or 2D label place that is not a finite number, a header or
peak line given twice, a note whose quote is not closed, and `pos`, `fq` or `rs` after the nested objects of a
peak.

## Limits

- Only 2D and 3D spectra are shown and edited. Other spectra of the project are
  copied unchanged apart from their data path.
- Spectra must be UCSF files; `.pzst` is refused.
- The data files are not copied: the new save files point to the original ones.
- Referencing (calibration) changes made in POCA are refused.
- Resonances are not removed from the project. Save As says so before writing
  when one was removed or renamed in POCA.
- Not written to POKY, kept in the sidecar: projects, spectra and peak lists
  added in POCA; new names of spectra and peak lists; peak labels (the POCA
  tags), colors, guesses, amplitudes, volumes, models and positions in other
  spectra; spin links, sequential links, residue assignments, candidates and
  types of spin systems; spins without a POKY name; shifts that differ between
  spectra; comments and other attributes, also those of projects, spectra and
  peak lists; sequences, samples, structures, Lua scripts and Lua records. Save As lists those that are present, with counts, before it writes,
  and Cancel writes nothing.
- Display settings (contour levels, folding, window layout and so on) and
  changes to the residue, system and spectrum types also go to the sidecar
  only; Save As does not list them.
- Sequences are not read or written; POKY group names are used as they are.

POCA Copyright (c) 2026, The Regents of The University of Colorado
