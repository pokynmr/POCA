# POCA Copyright (c) 2026, The Regents of The University of Colorado
# Test of CARA/PokyFile and the POKY report dialog:
# qmake && make && ./poky.app/Contents/MacOS/poky
QT += widgets testlib
CONFIG += console c++17
TARGET = poky
INCLUDEPATH += ../../NAF ../../CARA
HEADERS = ../../NAF/Gui/ScreenFit.h ../../CARA/PokyFile.h ../../CARA/PokyReportDlg.h
SOURCES = main.cpp ../../NAF/Gui/ScreenFit.cpp ../../CARA/PokyFile.cpp
