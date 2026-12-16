add_definitions(-DTRANSLATION_DOMAIN=\"freememorynotifier\")

########### KCM #########################

set(kcm_freememorynotifier_SRCS kcm_freememorynotifier.cpp)
ki18n_wrap_ui(kcm_freememorynotifier_SRCS freememorynotifier_prefs_base.ui)

add_library(kcm_freememorynotifier MODULE ${kcm_freememorynotifier_SRCS})

target_link_libraries(kcm_freememorynotifier
    KF6::KCMUtils
    KF6::I18n
    Qt6::DBus
)

install(TARGETS kcm_freememorynotifier  DESTINATION ${PLUGIN_INSTALL_DIR} )

########### KDED Module #################

set(kded_freememorynotifier_SRCS freememorynotifier.cpp module.cpp)
kconfig_add_kcfg_files(kded_freememorynotifier_SRCS settings.kcfgc)
qt_add_dbus_interface(kded_freememorynotifier_SRCS org.freedesktop.oom1.Manager.xml oomd_interface)

add_library(freememorynotifier MODULE ${kded_freememorynotifier_SRCS})

target_link_libraries(freememorynotifier
    KF6::ConfigWidgets
    KF6::DBusAddons
    KF6::I18n
    KF6::KIOCore
    KF6::KIOWidgets
    KF6::Notifications
    KSysGuard::ProcessCore
    Qt6::DBus
)

install(TARGETS freememorynotifier  DESTINATION ${KDE_INSTALL_PLUGINDIR}/kf6/kded )

########### install files ###############

install( FILES freememorynotifier.notifyrc  DESTINATION  ${KDE_INSTALL_KNOTIFYRCDIR} )
install( FILES freememorynotifier.kcfg  DESTINATION  ${KDE_INSTALL_KCFGDIR} )
