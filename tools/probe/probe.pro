# calc-probe: calc's engines on the command line (see probe.cpp). Not part of
# the package. Build it outside the source tree:
#   mkdir -p build/probe && cd build/probe && qmake6 ../../tools/probe/probe.pro && make -j"$(nproc)"
QT += core gui qml quick quickcontrols2 network dbus
CONFIG += c++17 release
TARGET = calc-probe
TEMPLATE = app

INCLUDEPATH += ../../src
LIBS += -lmpfr -lgmp
CONFIG += link_pkgconfig
PKGCONFIG += libqalculate libsecret-1

APP_SOURCES = $$files(../../src/*.cpp)
APP_SOURCES -= ../../src/main.cpp
SOURCES += probe.cpp $$APP_SOURCES
HEADERS += $$files(../../src/*.h)
