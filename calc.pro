QT += core gui qml quick quickcontrols2 network dbus
CONFIG += c++17 release
TARGET = calc
TEMPLATE = app

LIBS += -lmpfr -lgmp

HEADERS += $$files(src/*.h)
SOURCES += $$files(src/*.cpp)

RESOURCES += src/resources.qrc
