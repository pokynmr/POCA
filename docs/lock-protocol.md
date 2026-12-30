# Shared lock and recovery protocol for POKY project files (version 1)

POCA and POKY follow this so that only one of them writes a project at a time,
and so that a save that was interrupted is undone before the files are read.

POCA updates POKY projects in place with File > Save POKY Project.
Use POKY build 16 or later when both programs are running. See the
limitations below.

## Lock files

For a project or save file `P`, resolved to its real path (symbolic links
followed), the lock file is `P.lock` in the same folder: `a.proj.lock`,
`b.save.lock`.

- What is locked: the `.proj` and every `.save` it lists, each with its own lock,
  from open to close, autosave included. The POCA sidecar is covered by the lock
  of its `.proj`. Spectrum data files are not locked (nobody rewrites them).
- The lock is the operating system's lock on the open lock file, not the
  existence of the file.
- A lock file is **never deleted** and its content means nothing. Deleting one
  would let a second program lock a new file of the same name while the first
  still holds the old one.
- Stale locks: there is nothing to do. The operating system drops the lock when
  the process ends, however it ends. No process ids are read or compared.
- One process may open a file more than once; it counts its own uses and keeps
  one descriptor per file.
- The descriptor is not inherited by child processes.

| System | Calls |
|--------|-------|
| macOS, Linux | `open(P.lock, O_RDWR\|O_CREAT\|O_CLOEXEC, 0666)`, or if that fails `open(P.lock, O_RDONLY\|O_NONBLOCK\|O_CLOEXEC)`; `flock(fd, LOCK_EX\|LOCK_NB)`; released by `close(fd)` |
| Windows | `CreateFileW(P.lock, GENERIC_READ\|GENERIC_WRITE, FILE_SHARE_READ\|FILE_SHARE_WRITE, not inheritable, OPEN_ALWAYS)`, (or if that fails `GENERIC_READ` with `OPEN_EXISTING`), `LockFileEx(LOCKFILE_EXCLUSIVE_LOCK\|LOCKFILE_FAIL_IMMEDIATELY)` on one byte at offset 0x7FFFFFFF; released by `CloseHandle` |

## When a lock is not trusted

A lock counts only on a filesystem known to be local:

- macOS: `statfs` reports `MNT_LOCAL`;
- Linux: `statfs` type is ext2/3/4, XFS, Btrfs, tmpfs, F2FS, ZFS or overlayfs;
- Windows: not a UNC path, and `GetDriveTypeW` reports a fixed, removable or RAM
  drive.

Folders synchronised by a cloud service look local and are not detected.

The read-only open is for a lock file that belongs to another user: it still
excludes. A process that already holds a lock file under another name (two
spellings on a case-insensitive disk) reuses that lock; POKY identifies the lock
file by device and inode for this.

A lock that cannot be taken is one of two things:

- **Held by someone else** (`flock` gives `EWOULDBLOCK`, `LockFileEx` gives
  `ERROR_LOCK_VIOLATION` or `ERROR_IO_PENDING`). The program may still show the
  files but must not write over them, and offers a new name. It does not try
  again later, because what was read may be out of date by then. POKY writes no
  autosave beside the file while the other program still holds it.
- **Locking does not work** (any other error: the volume has no `flock`, the
  lock file cannot be opened or created). Both programs warn, still read, and
  still run recovery, without the lock. POKY warns once for the folder and
  autosaves and saves as it did before there were locks, still with the hash
  re-check. It must never be unable to save where it could before. POCA says so
  when it opens the project and does not update in place; Save As into a new
  folder works, which is all POCA could do before there were locks.

On a filesystem that is not known to be local, POCA does not update in place.
POKY still saves there as before and says so once: refusing would stop POKY
users whose home folders are on a network from saving at all, and POCA never
writes in place on such a filesystem.

## Versions

POCA updates in place only files that POKY wrote: first line
`<sparky project file by poky!>` or `<sparky save file by poky!>`, second line
`<version 0.1>`. Files with a Sparky header or another version get Save As only.
A recovery record of another version stops the open.

## Hash re-check

The writer keeps the SHA-256 of every file as it read it (or last wrote it) and
compares it just before writing. A difference stops the save. This is what
catches a program that does not lock. A read that is then cancelled does not
replace the kept value: the program still holds what it read before.

After a save that replaces a symbolic link by a file, the lock is taken again
under the new real path.

## Writing several files (a generation)

All under the locks of every file written.

1. Refuse if a recovery record is present (name the record in the message; a
   pointer whose record is gone does not count), if a file has more than one
   hard link, or if a hash differs.
2. Make `<proj>.generations/<time>-<pid>/` beside the project. Copy each file
   that will change into it (the generation backup). A backup is always a copy,
   never a hard link of the file. POCA names its backups `<n>-<name>` and keeps
   them afterwards; POKY names its backups `<n>` (digits only), backs up every
   file it writes and removes them when the save is over.
3. Write each new file as `<file>.poca-new-<unique>` beside its target (same
   volume), under a name no file has yet, flush it to disk, read it back,
   compare, and parse it again.
4. Compare the hashes again.
5. Write the recovery record `<proj>.recovery`, then a pointer
   `<file>.recovery` beside every other file written.
6. Rename the temporaries over the targets: save files, then the sidecar, the
   `.proj` **last**.
7. Delete `<proj>.recovery` (this completes the generation), then the pointers.

The record is text. Paths are relative to the folder of the record and use `/`.

    poky-recovery 1
    generation a.proj.generations/20260101-120000-000-4242
    file <sha256 before, or -> <sha256 after> <backup in generation, or -> <path>
    end

A pointer:

    poky-recovery-pointer 1
    ../Projects/a.proj.recovery

## Recovery before open

Before reading a file `F`, a program holding the lock of `F` looks for
`F.recovery`. A pointer leads to the record; a pointer whose record is gone is
deleted. For a record:

1. Lock every file it lists. If someone else holds one, do not open. Where
   locking does not work, go on without the lock.
2. Each file must have the content from before or from after. Anything else was
   written by someone else: change nothing, do not open, keep the record. The
   message names the record; the user may move it away to open the files as
   they are.
3. If every file has the new content, the save was complete. Otherwise put the
   old content back (from the backup, through a temporary and a rename) and
   remove files that did not exist before.
4. Delete the temporaries, POKY's backups (digits only, holding the content
   from before; the generation folder too if that leaves it empty), the record
   and the pointers. A `<file>.BAK` that is a hard link of `<file>` listed with
   such a backup is removed as well: builds of POKY before this rule made
   backups and `.BAK` as hard links. No other name of a file is removed.
   POCA's backups stay. A temporary is a file
   named `<file>.poca-new...` that holds the content after; any other file of
   such a name is somebody else's and stays.

A save file shared by two projects is found through its pointer, whichever
project is opened.

## What in-place update does not protect against

- A program that takes no lock: Sparky, and POKY before build 16. POCA sees what
  such a program saved before POCA writes (the hash re-check), but cannot stop
  its next save from replacing what POCA wrote. The files from before each POCA
  save stay in `<proj>.generations/`.
- Folders synchronised by a cloud service, which look local.

The original tests ran on macOS only. The lock tests later passed on
Linux with local storage. Windows and a real network filesystem remain
untested.

POKY's Save Project As keeps the paths of the save files; a spectrum that may
not be written has to be saved under a new name with Save Spectrum As, one at a
time.

POCA Copyright (c) 2026, The Regents of The University of Colorado
