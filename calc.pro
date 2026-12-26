QT += core gui qml quick quickcontrols2 network dbus
CONFIG += c++17 release
# The QML files are compiled into the program as byte code, so that the first
# start after an update does not compile them (about 100 ms). Byte code only:
# what runs is what Qt would have compiled at the first start.
CONFIG += qtquickcompiler
QMLCACHE_FLAGS += --only-bytecode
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
