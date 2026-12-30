# POCA Copyright (c) 2026, The Regents of The University of Colorado
"""A synthetic project for scripts/PocaToPoky.lua.

    python3 fixture.py <folder>

writes <folder>/project.cara (Korean names, two HSQC spectra with their own peak
lists, close peaks, assignments and labels, a list without a spectrum),
<folder>/empty.cara and the UCSF files they use.
"""

import os
import struct
import sys

SIZE = (64, 64)                      # 15N, 1H points
SW = (20.0 * 60.8, 4.0 * 600.0)      # Hz
SF = (60.8, 600.0)                   # MHz
CENTER = (118.0, 8.5)                # ppm


def ucsf(path, peaks):
    data = [0.0] * (SIZE[0] * SIZE[1])
    for n, h in peaks:
        at = [round((CENTER[w] + SW[w] / SF[w] / 2 - p) / (SW[w] / SF[w] / SIZE[w]))
              for w, p in enumerate((n, h))]
        for i in range(-3, 4):
            for j in range(-3, 4):
                if 0 <= at[0] + i < SIZE[0] and 0 <= at[1] + j < SIZE[1]:
                    data[(at[0] + i) * SIZE[1] + at[1] + j] = 1000.0 / (1 + i * i + j * j)
    header = (b'UCSF NMR'.ljust(10, b'\0') + bytes([2, 1, 0, 2])).ljust(180, b'\0')
    for w, nucleus in enumerate((b'15N', b'1H')):
        header += (nucleus.ljust(8, b'\0') + struct.pack('>iii', SIZE[w], SIZE[w], SIZE[w])
                   + struct.pack('>fff', SF[w], SW[w], CENTER[w])).ljust(128, b'\0')
    with open(path, 'wb') as f:
        f.write(header + struct.pack('>%df' % len(data), *data))


def x(text):
    return ''.join(c if 31 < ord(c) < 127 and c not in "'<>&" else '&#x%x;' % ord(c)
                   for c in text)


def spectrum(number, name, path):
    # POCA shows 1H first, the second dimension of the file.
    return ("<spectrum type='HSQC' id='%d' name='%s' path='%s' sample='0' relPath='%s'>\n"
            "<level pmax='10' pnoise='1' nmax='-10' nnoise='-1' thres='0' factor='1'/>\n"
            "<map view='0' spec='1'/>\n<map view='1' spec='0'/>\n</spectrum>\n"
            % (number, x(name), x(path), x(path)))


def spin(number, atom, shift, tag, system, off=0):
    return ("<spin id='%d' atom='%s' home='0' tag='%s' off='%d' final='0' sys='%d'>\n"
            "<pos spec='0' shift='%f'/>\n</spin>\n" % (number, atom, tag, off, system, shift))


def peak(number, home, pos, label='', spins=()):
    return ("<peak id='%d' home='%d' tag='%s' color='0'>\n"
            "<pos spec='%d' amp='5' vol='7' mdl='0'>\n" % (number, home, x(label), home)
            + ''.join("<dim pos='%f'/>\n" % p for p in pos) + '</pos>\n'
            + ''.join("<spin id='%d'/>\n" % s for s in spins) + '</peak>\n')


def peak_list(number, name, atoms, peaks, home):
    return ("<peaklist id='%d' name='%s' home='%d'>\n" % (number, x(name), home)
            + ''.join("<dim atom='%s'/>\n" % a for a in atoms) + ''.join(peaks)
            + '</peaklist>\n')


def repository(project, sequence='', spectra='', spins='', systems='', lists=''):
    hsqc = ("<spectrum-type name='HSQC'>\n"
            "<dim name='H' atom='H1' width='0.05'>\n<label tag='H' off='0' final='0'/>\n</dim>\n"
            "<dim name='N' atom='N15' width='0.05'>\n<label tag='N' off='0' final='0'/>\n</dim>\n"
            "</spectrum-type>\n")
    residues = ''.join(
        "<residue-type name='%s' short='%s' letter='%s' >\n</residue-type>\n" % t
        for t in [('Alanine', 'ALA', 'A'), ('Glycine', 'GLY', 'G')])
    return ("<?xml version='1.0' encoding='ISO-8859-1'?>\n"
            "<repository version='37' sub='0' creator='POCA 2.0.0a2' modified='x' author='test' "
            "template-by='' orig-template-by='' template-name=''>\n"
            "<library nterm='' cterm='' gensys=''>\n%s%s</library>\n"
            "<project name='%s' next='6' swf='1.0' x='0' y='0' z='0'>\n"
            "<sequence >\n%s</sequence>\n%s<spinbase>\n%s%s</spinbase>\n%s</project>\n"
            "</repository>\n" % (residues, hsqc, x(project), sequence, spectra, systems, spins, lists))


def write(folder):
    free, bound = os.path.join(folder, 'free.ucsf'), os.path.join(folder, 'bound.ucsf')
    ucsf(free, [(120.1, 8.11), (109.3, 8.55), (111.0, 7.0), (128.0, 9.5)])
    ucsf(bound, [(119.0, 8.3), (122.0, 8.9)])
    # Residue -1 cannot be written in a POKY peak name.
    sequence = ''.join("<residue id='%d' type='%s' nr='%d' chain=''/>\n" % r
                       for r in [(1, 'ALA', 11), (2, 'GLY', 12), (3, 'ALA', -1)])
    spectra = spectrum(1, '젝 hsqc', free) + spectrum(2, '결합 hsqc', bound)
    systems = ("<spinsys id='1' ass='1' />\n<spinsys id='2' ass='2' />\n<spinsys id='3' />\n"
               "<spinsys id='4' ass='3' />\n<link pred='1' succ='2'/>\n")
    spins = (spin(1, 'H1', 8.11, 'H', 1) + spin(2, 'N15', 120.1, 'N', 1)
             + spin(3, 'C13', 52.5, 'CA', 1) + spin(4, 'H1', 8.55, 'H', 2)
             + spin(5, 'N15', 109.3, 'N', 2) + spin(6, 'C13', 52.7, 'CA', 2, off=-1)
             + spin(7, 'H1', 7.70, 'H', 3) + spin(8, 'N15', 115.0, 'N', 3)
             + spin(9, 'H1', 6.50, 'H', 4) + spin(10, 'N15', 105.0, 'N', 4))
    lists = (
        peak_list(1, '자유 목록 젝', ['H1', 'N15'], [
            peak(1, 1, (7.000, 111.000), '작은 봉우리 젝 A'),
            peak(2, 1, (7.015, 111.150), 'minor B'),
            peak(3, 1, (7.015, 111.150), 'same place'),
            peak(4, 1, (9.500, 128.000), 'picked\tby hand', spins=[4, 0]),
            peak(5, 1, (8.120, 120.200), 'moved', spins=[1, 2]),
            peak(6, 1, (8.550, 109.300), 'on the spins'),
            peak(7, 1, (7.700, 115.000), 'no residue', spins=[7, 8]),
        ], home=1)
        + peak_list(2, '결합 목록', ['N15', 'H1'], [
            peak(8, 2, (119.000, 8.300), '결합에만')], home=2)
        + peak_list(3, 'CH list', ['H1', 'C13'], [
            peak(9, 1, (1.23, 17.5), 'methyl')], home=1))
    with open(os.path.join(folder, 'project.cara'), 'w') as f:
        f.write(repository('내 프로젝트', sequence, spectra, spins, systems, lists))
    with open(os.path.join(folder, 'empty.cara'), 'w') as f:
        f.write(repository('empty'))


if __name__ == '__main__':
    write(sys.argv[1])
