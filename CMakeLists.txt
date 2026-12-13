cmake_minimum_required(VERSION 3.22)
project(plasma-iwd-networkd VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(ECM 6.0 REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
include(KDEInstallDirs)
include(KDECMakeSettings)
include(ECMQmlModule)
include(FeatureSummary)

find_package(Qt6 6.6 REQUIRED COMPONENTS Core DBus Network Qml Quick)
find_package(Plasma 6.0 REQUIRED)
find_package(KF6Auth 6.0 REQUIRED)

option(BUILD_NM_COMPAT "Build the org.kde.plasma.networkmanagement compatibility module (conflicts with plasma-nm)" OFF)

add_subdirectory(src)
if(BUILD_NM_COMPAT)
    add_subdirectory(src/nmcompat)
endif()
plasma_install_package(package org.iwdnetworkd.applet)

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_subdirectory(tests)
endif()

feature_summary(WHAT ALL FATAL_ON_MISSING_REQUIRED_PACKAGES)
