# Qt Core only: shared with the root helper.
add_library(iwdprovisioning STATIC enterpriseprofile.cpp enterpriseprofile.h networkprofile.cpp networkprofile.h)
set_target_properties(iwdprovisioning PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(iwdprovisioning PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(iwdprovisioning PUBLIC Qt6::Core Qt6::Network)

set(backend_SRCS
    dbustypes.h
    iwdagent.cpp iwdagent.h
    iwdmanager.cpp iwdmanager.h
    networkmodel.cpp networkmodel.h
    networkdmanager.cpp networkdmanager.h
    linkmodel.cpp linkmodel.h
)

# Static core, shared by the QML plugin and the tests.
add_library(iwdnetworkdcore STATIC ${backend_SRCS})
set_target_properties(iwdnetworkdcore PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(iwdnetworkdcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(iwdnetworkdcore PUBLIC iwdprovisioning Qt6::Core Qt6::DBus Qt6::Network Qt6::Qml KF6::AuthCore)

ecm_add_qml_module(iwdnetworkdplugin URI org.iwdnetworkd.backend
    CLASS_NAME IwdNetworkdPlugin GENERATE_PLUGIN_SOURCE)
target_sources(iwdnetworkdplugin PRIVATE qmltypes.h)
target_link_libraries(iwdnetworkdplugin PRIVATE iwdnetworkdcore Qt6::Qml)
ecm_finalize_qml_module(iwdnetworkdplugin DESTINATION ${KDE_INSTALL_QMLDIR})

add_subdirectory(helper)
