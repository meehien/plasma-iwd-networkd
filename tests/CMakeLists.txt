add_executable(backendtest backendtest.cpp)
target_link_libraries(backendtest PRIVATE iwdnetworkdcore Qt6::Test KF6::AuthCore)
# Needs a system bus with mock_iwd.py and systemd-networkd running: see tests/run-tests.sh
add_test(NAME backendtest COMMAND backendtest)

# Click-through UI harness (not a unit test): ./bin/uiharness
find_package(KF6I18n REQUIRED)
add_executable(uiharness uiharness.cpp)
target_compile_definitions(uiharness PRIVATE UI_HARNESS_QML="${CMAKE_CURRENT_SOURCE_DIR}/harness.qml")
target_link_libraries(uiharness PRIVATE Qt6::Gui Qt6::Qml KF6::I18nQml)

add_executable(enterpriseprofiletest enterpriseprofiletest.cpp)
target_link_libraries(enterpriseprofiletest PRIVATE iwdnetworkdcore Qt6::Test)
add_test(NAME enterpriseprofiletest COMMAND enterpriseprofiletest)

if(BUILD_NM_COMPAT)
    add_executable(nmcompattest nmcompattest.cpp ../src/nmcompat/nmcompatstate.cpp)
    target_include_directories(nmcompattest PRIVATE ../src/nmcompat)
    target_link_libraries(nmcompattest PRIVATE iwdnetworkdcore Qt6::Test Qt6::Network Qt6::Qml KF6::I18n)
    target_compile_definitions(nmcompattest PRIVATE TRANSLATION_DOMAIN="plasma-iwd-networkd")
    add_test(NAME nmcompattest COMMAND nmcompattest)
endif()

add_executable(networkprofiletest networkprofiletest.cpp)
target_compile_definitions(networkprofiletest PRIVATE MIGRATION_DIR="${CMAKE_SOURCE_DIR}/migration")
target_link_libraries(networkprofiletest PRIVATE iwdprovisioning Qt6::Test)
add_test(NAME networkprofiletest COMMAND networkprofiletest)
