cmake_minimum_required(VERSION 3.16)
project(root-protection VERSION 2.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ORP_BUILD_GUI "Build Qt6 GUI" ON)
option(ORP_BUILD_TESTS "Build unit tests" ON)

add_library(orp_engine STATIC
  engine/src/Util.cpp
  engine/src/Json.cpp
  engine/src/Config.cpp
  engine/src/Detect.cpp
  engine/src/Health.cpp
  engine/src/FastSnap.cpp
  engine/src/Snap.cpp
  engine/src/Backup.cpp
  engine/src/Boot.cpp
  engine/src/Guard.cpp
  engine/src/Service.cpp
)
find_package(Threads REQUIRED)
target_link_libraries(orp_engine PUBLIC Threads::Threads)
target_include_directories(orp_engine PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/engine/include
)
target_compile_options(orp_engine PRIVATE -Wall -Wextra -Wno-unused-parameter)

add_executable(root-protection cli/main.cpp)
target_link_libraries(root-protection PRIVATE orp_engine)
install(TARGETS root-protection RUNTIME DESTINATION bin)

add_executable(orpd daemon/main.cpp)
target_link_libraries(orpd PRIVATE orp_engine)
install(TARGETS orpd RUNTIME DESTINATION bin)

if(ORP_BUILD_GUI)
  find_package(Qt6 COMPONENTS Core Gui Widgets QUIET)
  if(Qt6_FOUND)
    add_executable(oreon-root-protection
      gui/main.cpp
      gui/MainWindow.cpp
      gui/CliRunner.cpp
      gui/widgets/Sidebar.cpp
      gui/pages/OverviewPage.cpp
      gui/pages/SnapshotsPage.cpp
      gui/pages/BackupsPage.cpp
      gui/pages/SettingsPage.cpp
    )
    target_include_directories(oreon-root-protection PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/gui
    )
    target_link_libraries(oreon-root-protection PRIVATE
      Qt6::Core Qt6::Gui Qt6::Widgets
    )
    install(TARGETS oreon-root-protection RUNTIME DESTINATION bin)
    message(STATUS "GUI: oreon-root-protection will be built")
  else()
    message(WARNING "Qt6 not found; skipping GUI (install qt6-qtbase-devel / qt6-base-dev)")
  endif()
endif()

if(ORP_BUILD_TESTS)
  enable_testing()
  add_executable(orp_tests tests/test_engine.cpp)
  target_link_libraries(orp_tests PRIVATE orp_engine)
  add_test(NAME orp_tests COMMAND orp_tests)
endif()

install(FILES config/config.toml DESTINATION /etc/root-protection RENAME config.toml)
install(FILES guard/patterns.toml DESTINATION share/root-protection)
install(PROGRAMS guard/root-protection-guard.sh DESTINATION /etc/profile.d)
install(PROGRAMS guard/guard-lib.sh DESTINATION libexec/root-protection)
install(PROGRAMS grub/42_root-protection DESTINATION /etc/grub.d)
install(PROGRAMS grub/overlay-init DESTINATION libexec/root-protection)
install(PROGRAMS guard/rp-guard-shim DESTINATION libexec/root-protection/bin)
install(CODE "
  set(_bindir \"\$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/libexec/root-protection/bin\")
  foreach(_c rm rmdir mv cp shred find rsync chmod chown chgrp)
    execute_process(COMMAND \"${CMAKE_COMMAND}\" -E create_symlink rp-guard-shim \"\${_bindir}/\${_c}\")
  endforeach()
")
install(PROGRAMS scripts/regen-initramfs DESTINATION libexec/root-protection)
install(FILES guard/root-protection.sudoers DESTINATION /etc/sudoers.d PERMISSIONS OWNER_READ GROUP_READ RENAME root-protection)
install(FILES systemd/root-protection-initramfs.service DESTINATION lib/systemd/system)
install(PROGRAMS dracut/90root-protection/module-setup.sh dracut/90root-protection/rp-initramfs-overlay.sh
        DESTINATION lib/dracut/modules.d/90root-protection)
install(PROGRAMS hooks/dnf5/dnf-hook DESTINATION libexec/root-protection)
install(PROGRAMS hooks/dnf5/rp-conf-get.awk DESTINATION libexec/root-protection)
install(PROGRAMS scripts/fix-grub-layout DESTINATION libexec/root-protection)
install(FILES hooks/dnf/root_protection.conf DESTINATION /etc/dnf/plugins)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
install(FILES hooks/dnf/root_protection.py DESTINATION ${Python3_SITELIB}/dnf-plugins)
install(FILES hooks/dnf5/root-protection.actions DESTINATION /etc/dnf/libdnf5-plugins/actions.d)
install(FILES systemd/root-protection-snapshot.service DESTINATION lib/systemd/system)
install(FILES systemd/root-protection-snapshot.timer DESTINATION lib/systemd/system)
install(FILES systemd/root-protection-health.service DESTINATION lib/systemd/system)
install(FILES systemd/root-protection-health.timer DESTINATION lib/systemd/system)
install(FILES systemd/root-protection-weekly.service DESTINATION lib/systemd/system)
install(FILES systemd/root-protection-weekly.timer DESTINATION lib/systemd/system)
install(FILES systemd/orpd.service DESTINATION lib/systemd/system)
install(FILES packaging/org.oreon.RootProtection.desktop DESTINATION share/applications)
install(FILES polkit/org.oreon.RootProtection.policy DESTINATION share/polkit-1/actions)
