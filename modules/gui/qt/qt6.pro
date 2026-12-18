TEMPLATE = app

QT = core gui network qml svg quick widgets quickcontrols2
QTPLUGIN = qsvgicon qsvg qjpeg

CONFIG -= entrypoint
CONFIG -= debug_and_release
CONFIG += no_include_pwd

win32 {
!qtHaveModule(network): error("Terrikon requires Qt Network in the Windows Qt SDK")
QTPLUGIN += qwindows qmodernwindowsstyle
qtConfig(static) {
    QT_FOR_CONFIG += widgets-private
    !qtConfig(style-fusion): error("Terrikon requires the Widgets Fusion style in the static Windows Qt SDK")
    !qtConfig(schannel): error("Terrikon requires Schannel in the static Windows Qt SDK")
    QTPLUGIN.tls = qschannelbackend
}
}

linux {
QTPLUGIN += qxcb-glx-integration qxcb-egl-integration qxcb qwayland-generic qwayland-egl qgtk3 qxdgdesktopportal xdg-shell
}

macx {
QTPLUGIN += qcocoa qmacstyle
}

ios {
QTPLUGIN += qios
CONFIG += no_framework
}

emscripten {
QTPLUGIN += qwasm
}

qtHaveModule(gui-private) {
QT += gui-private
DEFINES += QT_GUI_PRIVATE
}

qtHaveModule(quick-private) {
QT += quick-private
DEFINES += QT_QUICK_PRIVATE
}

#Get default include paths for moc
#moc_incude_dirs is not a real command, it only serves as a marker for grepping
moc_include_dirs_target.commands = moc_include_dirs $$QMAKE_DEFAULT_INCDIRS
QMAKE_EXTRA_TARGETS += moc_include_dirs_target
