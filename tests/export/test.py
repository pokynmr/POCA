#!/usr/bin/env python3
# POCA Copyright (c) 2026, The Regents of The University of Colorado
"""Run scripts/PocaToPoky.lua on the fixture and check the package.

    python3 test.py path/to/POCA [folder to keep]
"""

import filecmp
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fixture  # noqa: E402

SCRIPT = os.path.join(HERE, '..', '..', 'scripts', 'PocaToPoky.lua')
failed = []


def check(name, ok, detail=''):
    print('%-4s %s' % ('ok' if ok else 'FAIL', name))
    if not ok:
        failed.append(name)
        print('     %s' % detail)


def export(poca, cara, target):
    env = dict(os.environ, POKY_EXPORT_DIR=target, QT_QPA_PLATFORM='offscreen',
               HOME=os.path.dirname(target))
    env.pop('POKY_EXPORT_PROJECT', None)
    run = subprocess.run([poca, '-b', cara, SCRIPT], env=env, capture_output=True, timeout=60)
    return run.stdout.decode('utf-8', 'replace') + run.stderr.decode('utf-8', 'replace')


def text(*parts):
    with open(os.path.join(*parts), encoding='utf-8') as f:
        return f.read()


def peaks(path):
    out = []
    for line in text(path).splitlines()[1:]:
        fields = line.split(None, 3)
        if fields:
            out.append((fields[0], fields[1], fields[2], fields[3].strip() if len(fields) > 3 else ''))
    return out


def main(poca, work):
    fixture.write(work)
    package = os.path.join(work, '내보내기 젝')
    log = export(poca, os.path.join(work, 'project.cara'), package)
    print(log)

    rows = [line.split('\t') for line in text(package, 'return.tsv').splitlines()]
    spectra = {r[1]: r for r in rows if r[0] == 'spectrum'}
    check('Korean names stay whole', sorted(spectra) == ['결합_hsqc', '젝_hsqc'], rows)
    check('project name is one word', ['sequence', '내_프로젝트', 'sequence.seq'] in rows, rows)
    check('paths are relative',
          [spectra[n][5] for n in sorted(spectra)] == ['Spectra/결합_hsqc.ucsf', 'Spectra/젝_hsqc.ucsf'], rows)
    check('UCSF files are copies',
          filecmp.cmp(os.path.join(work, 'free.ucsf'), os.path.join(package, 'Spectra', '젝_hsqc.ucsf'), False)
          and filecmp.cmp(os.path.join(work, 'bound.ucsf'), os.path.join(package, 'Spectra', '결합_hsqc.ucsf'), False))

    free = peaks(os.path.join(package, 'peaks', '젝_hsqc.list'))
    bound = peaks(os.path.join(package, 'peaks', '결합_hsqc.list'))
    # File order is 15N, 1H.
    expected = [
        ('?-?', '111.000', '7.000', '작은 봉우리 젝 A'),
        ('?-?', '111.150', '7.015', 'minor B'),
        ('?-?', '111.150', '7.015', 'same place'),
        ('?-G12H', '128.000', '9.500', 'picked by hand'),
        ('A11N-H', '120.200', '8.120', 'moved'),
        ('G12N-H', '109.300', '8.550', 'on the spins'),
        ('?-?', '115.000', '7.700', 'no residue [POCA: spin 7 H (system 3), spin 8 N (system 3)]'),
        ('?-?', '105.000', '6.500', '[POCA: A-1H, A-1N]'),
    ]
    for line in expected:
        check('free: %s %s %s' % line[:3], line in free, free)
    at = [(p[1], p[2]) for p in free]
    check('a list peak replaces the inferred one', at.count(('120.100', '8.110')) == 0
          and at.count(('109.300', '8.550')) == 1 and at.count(('115.000', '7.700')) == 1, free)
    check('the list with another home stays out', not any('결합' in p[3] for p in free), free)
    check('its own home gets it', ('?-?', '119.000', '8.300', '결합에만') in bound, bound)
    check('the other list stays out', not any('minor' in p[3] for p in bound), bound)

    resonances = [r.split() for r in text(package, 'resonances.list').splitlines()[2:]]
    atoms = [(r[0], r[1]) for r in resonances]
    check('one row per atom', len(atoms) == len(set(atoms)), resonances)
    check('own-residue shift wins', ['A11', 'CA', '13C', '52.500', '0.000', '0'] in resonances, resonances)

    check('log: list written', '자유 목록 젝: 7 peaks in peaks/젝_hsqc.list' in log)
    check('log: list written to its home', '결합 목록: 1 peaks in peaks/결합_hsqc.list' in log)
    check('log: unmatched list', 'CH list NOT exported' in log)
    check('log: nothing skipped', 'skipped' not in log)
    report = text(package, 'export-report.txt')
    check('the report is kept in the package', 'CH list NOT exported' in report, report)

    moved = os.path.join(work, 'moved')
    shutil.move(package, moved)
    for name in ('free.ucsf', 'bound.ucsf'):
        os.remove(os.path.join(work, name))
    check('the moved package is complete',
          all(os.path.isfile(os.path.join(moved, r[i])) for r in spectra.values() for i in (2, 5)))

    fixture.write(work)
    missing = os.path.join(work, 'missing')
    # A folder where the UCSF file goes: that spectrum cannot be written.
    os.makedirs(os.path.join(missing, 'Spectra', '젝_hsqc.ucsf'))
    log = export(poca, os.path.join(work, 'project.cara'), missing)
    check('a skipped spectrum is reported', 'skipped 젝 hsqc' in log, log)
    check('its list is reported, not claimed',
          '자유 목록 젝 NOT exported: its spectrum 젝 hsqc was skipped' in log
          and '자유 목록 젝: 7 peaks' not in log, log)

    empty = os.path.join(work, 'empty')
    log = export(poca, os.path.join(work, 'empty.cara'), empty)
    check('an empty project makes no package',
          'no spectrum was exported' in log and not os.path.exists(os.path.join(empty, 'return.tsv')), log)

    print('%d failed' % len(failed))
    return 1 if failed else 0


if __name__ == '__main__':
    if len(sys.argv) > 2:
        os.makedirs(sys.argv[2])
        sys.exit(main(os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])))
    with tempfile.TemporaryDirectory() as folder:
        sys.exit(main(os.path.abspath(sys.argv[1]), folder))
