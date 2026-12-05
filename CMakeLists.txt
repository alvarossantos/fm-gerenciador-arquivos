cmake_minimum_required(VERSION 3.16)
project(prisma VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets Svg)

add_executable(prisma
  resources/themes.qrc
  resources/icons.qrc
  src/main.cpp
  src/MainWindow.cpp
  src/FileTab.cpp
  src/ThemeManager.cpp
  src/SettingsMigration.cpp
  src/PrismaStyle.cpp
  src/PrismaMotion.cpp
  src/PrismaToolButton.cpp
  src/MenuHoverStyle.cpp
  src/ThumbnailProxy.cpp
  src/UiPreferences.cpp
  src/PrismaIcons.cpp
  src/PrismaMenu.cpp
  src/PropertiesDialog.cpp
  src/FileOperations.cpp
  src/OperationsManager.cpp
  src/OperationsPanel.cpp
  src/FavoritesModel.cpp
  src/RecentesModel.cpp
  src/RecentesManager.cpp
  src/RecentesWorker.cpp
  src/TrashService.cpp
  src/TrashModel.cpp
)
target_link_libraries(prisma PRIVATE Qt6::Widgets Qt6::Svg)
target_compile_options(prisma PRIVATE -Wall -Wextra)

include(CheckIPOSupported)
check_ipo_supported(RESULT ipo_ok OUTPUT ipo_msg)
if(ipo_ok AND CMAKE_BUILD_TYPE STREQUAL "Release")
  set_property(TARGET prisma PROPERTY INTERPROCEDURAL_OPTIMIZATION ON)
endif()

install(TARGETS prisma RUNTIME DESTINATION bin)
install(FILES packaging/prisma.desktop DESTINATION share/applications)

include(CTest)
if(BUILD_TESTING)
  find_package(Qt6 REQUIRED COMPONENTS Test)
  add_executable(favorites_test tests/favorites_test.cpp src/FavoritesModel.cpp)
  target_include_directories(favorites_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(favorites_test PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME favorites_test COMMAND favorites_test)
  set_tests_properties(favorites_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_executable(recentes_test tests/recentes_test.cpp src/RecentesModel.cpp)
  target_include_directories(recentes_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(recentes_test PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME recentes_test COMMAND recentes_test)
  set_tests_properties(recentes_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(recentes_manager_test tests/recentes_manager_test.cpp src/RecentesManager.cpp src/RecentesModel.cpp src/RecentesWorker.cpp)
  target_include_directories(recentes_manager_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(recentes_manager_test PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME recentes_manager_test COMMAND recentes_manager_test)
  set_tests_properties(recentes_manager_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(theme_manager_test tests/theme_manager_test.cpp src/ThemeManager.cpp src/PrismaStyle.cpp resources/themes.qrc)
  target_include_directories(theme_manager_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(theme_manager_test PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME theme_manager_test COMMAND theme_manager_test)
  set_tests_properties(theme_manager_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_executable(trash_test tests/trash_test.cpp src/TrashService.cpp src/TrashModel.cpp)
  target_include_directories(trash_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(trash_test PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME trash_test COMMAND trash_test)
  set_tests_properties(trash_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME bench_smoke COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/bench_smoke.sh $<TARGET_FILE:prisma>)
  add_executable(filetab_test tests/filetab_test.cpp src/PrismaMenu.cpp src/FileTab.cpp src/FavoritesModel.cpp src/ThumbnailProxy.cpp src/UiPreferences.cpp src/PropertiesDialog.cpp src/RecentesModel.cpp src/RecentesManager.cpp src/RecentesWorker.cpp src/TrashService.cpp src/TrashModel.cpp src/PrismaStyle.cpp src/PrismaMotion.cpp src/PrismaToolButton.cpp src/MenuHoverStyle.cpp)
  target_include_directories(filetab_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(filetab_test PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME filetab_test COMMAND filetab_test)
  set_tests_properties(filetab_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_executable(mainwindow_test tests/mainwindow_test.cpp src/MainWindow.cpp src/FileTab.cpp src/FavoritesModel.cpp src/ThemeManager.cpp src/ThumbnailProxy.cpp src/UiPreferences.cpp src/PropertiesDialog.cpp src/FileOperations.cpp src/OperationsManager.cpp src/OperationsPanel.cpp src/RecentesManager.cpp src/RecentesWorker.cpp src/RecentesModel.cpp src/TrashService.cpp src/TrashModel.cpp resources/themes.qrc resources/icons.qrc src/PrismaIcons.cpp src/PrismaMenu.cpp src/PrismaStyle.cpp src/PrismaMotion.cpp src/PrismaToolButton.cpp src/MenuHoverStyle.cpp)
  target_include_directories(mainwindow_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(mainwindow_test PRIVATE Qt6::Widgets Qt6::Svg Qt6::Test)
  add_test(NAME mainwindow_test COMMAND mainwindow_test)
  set_tests_properties(mainwindow_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_executable(uipreferences_test tests/uipreferences_test.cpp src/UiPreferences.cpp)
  target_include_directories(uipreferences_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(uipreferences_test PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME uipreferences_test COMMAND uipreferences_test)
  set_tests_properties(uipreferences_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_executable(properties_dialog_test tests/properties_dialog_test.cpp src/PropertiesDialog.cpp src/UiPreferences.cpp)
  target_include_directories(properties_dialog_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(properties_dialog_test PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME properties_dialog_test COMMAND properties_dialog_test)
  set_tests_properties(properties_dialog_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_executable(prisma_style_test tests/prisma_style_test.cpp src/PrismaStyle.cpp src/PrismaMotion.cpp)
  target_include_directories(prisma_style_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(prisma_style_test PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
  add_test(NAME prisma_style_test COMMAND prisma_style_test)
  set_tests_properties(prisma_style_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(toolbutton_state_test tests/toolbutton_state_test.cpp src/PrismaToolButton.cpp src/PrismaStyle.cpp src/PrismaMotion.cpp)
  target_include_directories(toolbutton_state_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(toolbutton_state_test PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME toolbutton_state_test COMMAND toolbutton_state_test)
  set_tests_properties(toolbutton_state_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(menu_hover_test tests/menu_hover_test.cpp src/MenuHoverStyle.cpp src/PrismaStyle.cpp src/PrismaMotion.cpp)
  target_include_directories(menu_hover_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(menu_hover_test PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME menu_hover_test COMMAND menu_hover_test)
  set_tests_properties(menu_hover_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(folder_transition_test tests/folder_transition_test.cpp src/FileTab.cpp src/FavoritesModel.cpp src/ThumbnailProxy.cpp src/UiPreferences.cpp src/PropertiesDialog.cpp src/RecentesModel.cpp src/RecentesManager.cpp src/RecentesWorker.cpp src/TrashService.cpp src/TrashModel.cpp src/PrismaMenu.cpp src/PrismaStyle.cpp src/PrismaMotion.cpp src/PrismaToolButton.cpp src/MenuHoverStyle.cpp)
  target_include_directories(folder_transition_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(folder_transition_test PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME folder_transition_test COMMAND folder_transition_test)
  set_tests_properties(folder_transition_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(settings_migration_test tests/settings_migration_test.cpp src/SettingsMigration.cpp)
  target_include_directories(settings_migration_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(settings_migration_test PRIVATE Qt6::Core Qt6::Test)
  add_test(NAME settings_migration_test COMMAND settings_migration_test)
  set_tests_properties(settings_migration_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME settings_migration_e2e
    COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/settings_migration_e2e.sh $<TARGET_FILE:prisma>)
  set_tests_properties(settings_migration_e2e PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    TIMEOUT 300)
  # Segunda execução usando o binário instalado em um prefixo temporário, para
  # cobrir o disparo pelo .desktop instalado (exe = <prefixo>/bin/prisma).
  add_test(NAME settings_launcher_e2e
    COMMAND ${CMAKE_COMMAND} -E env
      PRISMA_PREFIX=${CMAKE_CURRENT_BINARY_DIR}/install-prefix
      PRISMA_SOURCE_BIN=$<TARGET_FILE:prisma>
      bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/settings_launcher_e2e.sh)
  set_tests_properties(settings_launcher_e2e PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300)

  add_executable(operations_test tests/operations_test.cpp src/FileOperations.cpp src/OperationsManager.cpp src/OperationsPanel.cpp)
  target_include_directories(operations_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(operations_test PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME operations_test COMMAND operations_test)
  set_tests_properties(operations_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
