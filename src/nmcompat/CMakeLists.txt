# org.kde.plasma.networkmanagement compatibility module. Same install path as
# plasma-nm's module, so only build it for a package that replaces plasma-nm.
find_package(KF6I18n 6.0 REQUIRED)
ecm_add_qml_module(plasmanmcompat URI org.kde.plasma.networkmanagement
    CLASS_NAME PlasmaNmCompatPlugin GENERATE_PLUGIN_SOURCE)
target_sources(plasmanmcompat PRIVATE nmcompatstate.cpp nmcompatstate.h nmcompattypes.cpp nmcompattypes.h)
target_link_libraries(plasmanmcompat PRIVATE iwdnetworkdcore Qt6::Network Qt6::Qml KF6::I18n)
ecm_finalize_qml_module(plasmanmcompat DESTINATION ${KDE_INSTALL_QMLDIR})

target_compile_definitions(plasmanmcompat PRIVATE TRANSLATION_DOMAIN="plasma-iwd-networkd")
