cmake_minimum_required(VERSION 3.24)
project(fedora-marketplace VERSION 0.1.26 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
include(GNUInstallDirs)
include(CTest)
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Widgets Quick QuickControls2 Network DBus Concurrent Xml)
find_package(ZLIB REQUIRED)
find_package(KF6I18n REQUIRED)
find_package(KF6ColorScheme 6.19 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-unix-2.0)
pkg_check_modules(FLATPAK_HEADERS QUIET IMPORTED_TARGET flatpak)
find_library(FLATPAK NAMES flatpak libflatpak.so.0 REQUIRED)
add_executable(fedora-marketplace src/main.cpp src/catalog.cpp src/controller.cpp src/packagekit.cpp src/flatpak.cpp src/appimage.cpp)
set(MARKETPLACE_UI_FILES
  qml/Main.qml qml/StoreButton.qml qml/StoreScrollBar.qml qml/Shield.qml
  qml/Surface.qml qml/Title.qml qml/AppHeading.qml qml/SearchField.qml qml/StoreSwitch.qml qml/StoreDialog.qml qml/Hero.qml qml/PrimaryButton.qml qml/AppIcon.qml qml/FilterField.qml
  qml/TransactionDialog.qml qml/CatalogPage.qml qml/CategorySidebar.qml qml/DetailsPage.qml
  qml/UpdatesPage.qml qml/ActivityPage.qml qml/SettingsPage.qml qml/AddonsPage.qml assets/io.github.FedoraMarketplace.png
)

# RPM builds can give different source files the same reproducible timestamp.
# Give changed UI resources new URLs so Qt does not reuse an older compiled UI.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${MARKETPLACE_UI_FILES})
set(MARKETPLACE_UI_FINGERPRINT "")
foreach(file IN LISTS MARKETPLACE_UI_FILES)
  file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/${file}" digest)
  string(APPEND MARKETPLACE_UI_FINGERPRINT "${file}:${digest}\n")
endforeach()
string(SHA256 MARKETPLACE_UI_HASH "${MARKETPLACE_UI_FINGERPRINT}")
set(MARKETPLACE_UI_PREFIX "/umbrella/${PROJECT_VERSION}/${MARKETPLACE_UI_HASH}")
qt_add_resources(fedora-marketplace ui PREFIX "${MARKETPLACE_UI_PREFIX}" FILES ${MARKETPLACE_UI_FILES})
qt_add_resources(fedora-marketplace github PREFIX "/" FILES assets/github-featured.json)
qt_add_resources(fedora-marketplace schemes PREFIX "/schemes" FILES assets/UmbrellaDark.colors assets/UmbrellaLight.colors)
target_link_libraries(fedora-marketplace PRIVATE Qt6::Widgets Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::DBus Qt6::Concurrent Qt6::Xml ZLIB::ZLIB PkgConfig::GIO KF6::I18nQml KF6::ColorScheme ${FLATPAK})
if(TARGET PkgConfig::FLATPAK_HEADERS)
  target_link_libraries(fedora-marketplace PRIVATE PkgConfig::FLATPAK_HEADERS)
endif()
target_compile_options(fedora-marketplace PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(fedora-marketplace PRIVATE
  MARKETPLACE_VERSION="${PROJECT_VERSION}"
  MARKETPLACE_UI_PREFIX="${MARKETPLACE_UI_PREFIX}"
)
install(TARGETS fedora-marketplace RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/io.github.FedoraMarketplace.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES packaging/io.github.FedoraMarketplace.policy DESTINATION ${CMAKE_INSTALL_DATADIR}/polkit-1/actions)
install(FILES packaging/io.github.FedoraMarketplace.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
# Keep the desktop ID stable and give KDE a new icon name to invalidate cached branding.
set(MARKETPLACE_DESKTOP_ICON "io.github.FedoraMarketplace.Blue")
install(FILES assets/io.github.FedoraMarketplace.png
  DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/apps RENAME "${MARKETPLACE_DESKTOP_ICON}.png")
foreach(size IN ITEMS 16 22 24 32 48 64 128)
  install(FILES "assets/launcher-${size}.png"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps" RENAME "${MARKETPLACE_DESKTOP_ICON}.png")
endforeach()
if(BUILD_TESTING)
  add_executable(marketplace-tests tests/catalog.cpp src/catalog.cpp src/flatpak.cpp src/appimage.cpp)
  qt_add_resources(marketplace-tests github PREFIX "/" FILES assets/github-featured.json)
  target_link_libraries(marketplace-tests PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Xml ZLIB::ZLIB PkgConfig::GIO ${FLATPAK})
  if(TARGET PkgConfig::FLATPAK_HEADERS)
    target_link_libraries(marketplace-tests PRIVATE PkgConfig::FLATPAK_HEADERS)
  endif()
  add_test(NAME catalog COMMAND marketplace-tests)
  set_tests_properties(catalog PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  find_program(DBUS_RUN_SESSION dbus-run-session)
  if(DBUS_RUN_SESSION)
    add_executable(packagekit-tests tests/packagekit.cpp src/packagekit.cpp)
    target_include_directories(packagekit-tests PRIVATE src)
    target_link_libraries(packagekit-tests PRIVATE Qt6::DBus)
    add_test(NAME packagekit-authorization COMMAND "${DBUS_RUN_SESSION}" -- $<TARGET_FILE:packagekit-tests>)
  endif()
endif()
