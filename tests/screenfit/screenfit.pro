# POCA Copyright (c) 2026, The Regents of The University of Colorado
# Test of NAF/Gui/ScreenFit: qmake && make && ./screenfit.app/Contents/MacOS/screenfit
QT += widgets testlib
CONFIG += console c++17
TARGET = screenfit
INCLUDEPATH += ../../NAF
HEADERS = ../../NAF/Gui/ScreenFit.h
SOURCES = main.cpp ../../NAF/Gui/ScreenFit.cpp
