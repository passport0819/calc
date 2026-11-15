QT += core gui qml quick quickcontrols2 network dbus
CONFIG += c++17 release
TARGET = calc
TEMPLATE = app

LIBS += -lmpfr -lgmp
# libqalculate (GPL-2.0-or-later) is linked in for the Standard notepad, so a
# calc package that is passed on comes under the GPL; calc's own code stays MIT.
CONFIG += link_pkgconfig
PKGCONFIG += libqalculate libsecret-1

HEADERS += $$files(src/*.h)
SOURCES += $$files(src/*.cpp)

RESOURCES += src/resources.qrc
