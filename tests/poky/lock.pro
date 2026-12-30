# POCA Copyright (c) 2026, The Regents of The University of Colorado
# Test of CARA/PokyLock with real processes:
# qmake lock.pro && make && ./lock
QT = core
CONFIG += console c++17
CONFIG -= app_bundle
TARGET = lock
INCLUDEPATH += ../../CARA
HEADERS = ../../CARA/PokyFile.h ../../CARA/PokyLock.h
SOURCES = lock.cpp ../../CARA/PokyFile.cpp ../../CARA/PokyLock.cpp
