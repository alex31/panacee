cmake_minimum_required(VERSION 3.28)
project(panacee VERSION 0.1.2 LANGUAGES CXX)
if(DEFINED PANACEE_PACKAGE_VERSION AND NOT PANACEE_PACKAGE_VERSION STREQUAL PROJECT_VERSION)
  message(FATAL_ERROR "Versions différentes dans debian/changelog (${PANACEE_PACKAGE_VERSION}) et CMake (${PROJECT_VERSION})")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
# L'analyse des modules C++20 de GCC échoue si le chemin contient un accent (« panacée »).
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
add_compile_options(-Wall -Wextra)

include(GNUInstallDirs)
find_package(Qt6 6.8 REQUIRED COMPONENTS Concurrent Core Network Sql Widgets Test)

qt_add_resources(LANGUAGES src/core/languages.qrc)
add_library(panacee_core STATIC
  ${LANGUAGES}
  src/core/language.cpp
  src/core/textedit.cpp
  src/core/openaiprovider.cpp
  src/core/config.cpp
  src/core/checksession.cpp
  src/core/checksession.h
  src/core/corpus.cpp)
target_include_directories(panacee_core PUBLIC src/core)
target_link_libraries(panacee_core PUBLIC Qt6::Core Qt6::Network)


# Moteur local : optimisé même en débogage, l'entraînement serait trop lent sinon.
add_library(panacee_moteur STATIC
  src/moteur/lexicon.cpp src/moteur/sentence.cpp src/moteur/parser.cpp src/moteur/corrector.cpp src/moteur/subject.cpp src/moteur/rules.cpp src/moteur/words.cpp
  src/moteur/spelling.cpp src/moteur/associations.cpp src/moteur/usage.cpp src/moteur/clauses.cpp src/moteur/english.cpp src/moteur/engine.cpp)
file(COPY data/moteur DESTINATION ${CMAKE_BINARY_DIR})
install(DIRECTORY data/moteur DESTINATION ${CMAKE_INSTALL_DATADIR}/panacee)
target_include_directories(panacee_moteur PUBLIC src/moteur)
target_link_libraries(panacee_moteur PUBLIC Qt6::Core)
target_compile_options(panacee_moteur PRIVATE -O3)
add_executable(panacee-entraineur src/moteur/entraineur.cpp src/moteur/usage_train.cpp)
target_link_libraries(panacee-entraineur PRIVATE panacee_moteur)

qt_add_resources(RELIABILITY src/local/fiabilite.qrc)
add_library(panacee_local STATIC
  ${RELIABILITY}
  src/local/fusion.cpp src/local/fusion.h
  src/local/grammalecte.cpp src/local/grammalecte.h
  src/local/localtext.cpp src/local/localtext.h
  src/local/localprovider.cpp src/local/localprovider.h)
target_include_directories(panacee_local PUBLIC src/local)
target_link_libraries(panacee_local PUBLIC panacee_core PRIVATE panacee_moteur Qt6::Concurrent)

# Dictionnaires : la base, trop grosse pour le dépôt, se fabrique avec outils/dictionnaire/construire.sh.
add_executable(panacee-extraction src/dico/extraction.cpp)
target_link_libraries(panacee-extraction PRIVATE panacee_moteur)
add_library(panacee_dico STATIC
  src/dico/conjugator.cpp src/dico/conjugator.h src/dico/dictionary.cpp src/dico/dictionary.h src/dico/elision.h)
target_include_directories(panacee_dico PUBLIC src/dico)
target_link_libraries(panacee_dico PUBLIC Qt6::Core Qt6::Sql panacee_moteur)
if(EXISTS ${CMAKE_SOURCE_DIR}/data/dico/dictionnaire.sqlite)
  install(FILES data/dico/dictionnaire.sqlite DESTINATION ${CMAKE_INSTALL_DATADIR}/panacee/dico)
endif()
# Un lien plutôt qu'une copie ; il attend la base si elle n'est pas encore fabriquée.
file(CREATE_LINK ${CMAKE_SOURCE_DIR}/data/dico ${CMAKE_BINARY_DIR}/dico SYMBOLIC)

# Typographie et style, facultatifs. Les règles sont dans src/style/tables.
qt_add_resources(STYLE_TABLES src/style/style.qrc)
add_library(panacee_style STATIC
  src/style/typography.cpp src/style/style.cpp src/style/rules.cpp src/style/zones.cpp src/style/resources.cpp
  ${STYLE_TABLES})
target_include_directories(panacee_style PUBLIC src/style)
target_link_libraries(panacee_style PUBLIC panacee_core PRIVATE panacee_moteur)

add_library(panacee_ui STATIC
  src/app/settings.cpp src/app/settings.h
  src/app/update.cpp src/app/update.h
  src/app/correctoredit.cpp src/app/correctoredit.h
  src/app/correctionpreview.cpp src/app/correctionpreview.h
  src/app/busybanner.cpp src/app/busybanner.h
  src/app/connector.cpp src/app/connector.h
  src/app/issuelist.cpp src/app/issuelist.h
  src/app/mailfile.cpp src/app/mailfile.h
  src/app/wordcraft.cpp src/app/wordcraft.h
  src/app/helpdialog.cpp src/app/helpdialog.h
  src/app/dictionarywindow.cpp src/app/dictionarywindow.h
  src/app/correctorwindow.cpp src/app/correctorwindow.h)
target_include_directories(panacee_ui PUBLIC src/app)
target_link_libraries(panacee_ui PUBLIC panacee_core panacee_dico panacee_local panacee_style Qt6::Concurrent Qt6::Widgets)

add_executable(panacee-cli src/cli/main.cpp)
target_link_libraries(panacee-cli PRIVATE panacee_core panacee_local panacee_style)

add_executable(panacee src/app/main.cpp)
target_link_libraries(panacee PRIVATE panacee_ui)

add_executable(panacee-connecteur src/app/connector_main.cpp)
target_link_libraries(panacee-connecteur PRIVATE panacee_ui)

foreach(cible panacee panacee-cli panacee-connecteur)
  target_compile_definitions(${cible} PRIVATE PANACEE_VERSION="${PROJECT_VERSION}")
endforeach()

# Extensions : le même code pour les deux, seul le manifeste change.
set(COMMUN ${CMAKE_SOURCE_DIR}/connecteurs/commun)
foreach(application firefox thunderbird)
  set(MANIFESTE ${CMAKE_SOURCE_DIR}/connecteurs/${application}/manifest.json)
  set(PAQUET ${CMAKE_BINARY_DIR}/extension-${application})
  add_custom_command(OUTPUT panacee-${application}.xpi
    COMMAND ${CMAKE_COMMAND} -E make_directory ${PAQUET}
    COMMAND ${CMAKE_COMMAND} -E copy ${COMMUN}/champ.js ${COMMUN}/fond.js ${COMMUN}/panacee.svg ${MANIFESTE} ${PAQUET}
    COMMAND ${CMAKE_COMMAND} -E chdir ${PAQUET} ${CMAKE_COMMAND} -E tar cf
            ${CMAKE_BINARY_DIR}/panacee-${application}.xpi --format=zip champ.js fond.js manifest.json panacee.svg
    DEPENDS ${COMMUN}/champ.js ${COMMUN}/fond.js ${COMMUN}/panacee.svg ${MANIFESTE} VERBATIM)
  add_custom_target(extension-${application} ALL DEPENDS panacee-${application}.xpi)
endforeach()
# LibreOffice range ses extensions dans le même genre d'archive.
set(LIBREOFFICE ${CMAKE_SOURCE_DIR}/connecteurs/libreoffice)
file(GLOB_RECURSE FICHIERS_LO RELATIVE ${LIBREOFFICE} CONFIGURE_DEPENDS
     ${LIBREOFFICE}/*.py ${LIBREOFFICE}/*.x?? ${LIBREOFFICE}/*.png)
list(TRANSFORM FICHIERS_LO PREPEND ${LIBREOFFICE}/ OUTPUT_VARIABLE SOURCES_LO)
add_custom_command(OUTPUT panacee-libreoffice.oxt
  COMMAND ${CMAKE_COMMAND} -E chdir ${LIBREOFFICE} ${CMAKE_COMMAND} -E tar cf
          ${CMAKE_BINARY_DIR}/panacee-libreoffice.oxt --format=zip ${FICHIERS_LO}
  DEPENDS ${SOURCES_LO} VERBATIM)
add_custom_target(extension-libreoffice ALL DEPENDS panacee-libreoffice.oxt)

install(TARGETS panacee panacee-cli panacee-connecteur)
install(FILES
  ${CMAKE_BINARY_DIR}/panacee-firefox.xpi
  ${CMAKE_BINARY_DIR}/panacee-thunderbird.xpi
  ${CMAKE_BINARY_DIR}/panacee-libreoffice.oxt
  DESTINATION ${CMAKE_INSTALL_DATADIR}/panacee)
# Le portail du bureau ne partage pas forcément le PATH du terminal.
# Résoudre le chemin à l'installation pour respecter « cmake --install --prefix ».
string(CONFIGURE [=[
  set(executable "@CMAKE_INSTALL_BINDIR@/panacee")
  cmake_path(ABSOLUTE_PATH executable BASE_DIRECTORY "${CMAKE_INSTALL_PREFIX}" NORMALIZE)
  # Exec est décodé deux fois : valeur du fichier .desktop, puis argument entre guillemets.
  foreach(char IN ITEMS "\\" "\"" "`" "$")
    string(REPLACE "${char}" "\\${char}" executable "${executable}")
  endforeach()
  string(REPLACE "\\" "\\\\" executable "${executable}")
  string(REPLACE "%" "%%" executable "${executable}")
  configure_file("@CMAKE_CURRENT_SOURCE_DIR@/data/panacee.desktop.in"
                 "@CMAKE_CURRENT_BINARY_DIR@/panacee.desktop" @ONLY)
]=] installer_lanceur @ONLY)
install(CODE "${installer_lanceur}" COMPONENT Lanceur)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/panacee.desktop" DESTINATION ${CMAKE_INSTALL_DATADIR}/applications COMPONENT Lanceur)
install(FILES data/panacee.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)

enable_testing()
add_executable(tst_core tests/tst_core.cpp)
target_link_libraries(tst_core PRIVATE panacee_core Qt6::Test)
add_test(NAME core COMMAND tst_core)
add_executable(tst_update tests/tst_update.cpp)
target_link_libraries(tst_update PRIVATE panacee_ui Qt6::Test)
add_test(NAME update COMMAND tst_update)
add_executable(tst_window tests/tst_window.cpp)
target_link_libraries(tst_window PRIVATE panacee_ui Qt6::Test)
# Hôte factice pour l'essai de bout en bout dans Firefox (tests/firefox/essai.py).
add_executable(hote-essai tests/firefox/hote_essai.cpp)
target_link_libraries(hote-essai PRIVATE panacee_ui)
add_test(NAME window COMMAND tst_window)
set_tests_properties(window PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
add_executable(tst_wordcraft tests/tst_wordcraft.cpp)
target_link_libraries(tst_wordcraft PRIVATE panacee_ui Qt6::Test)
add_test(NAME wordcraft COMMAND tst_wordcraft)
set_tests_properties(wordcraft PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
add_executable(tst_local tests/tst_local.cpp)
target_link_libraries(tst_local PRIVATE panacee_local Qt6::Test)
add_test(NAME local COMMAND tst_local)
add_executable(tst_moteur tests/tst_moteur.cpp)
target_link_libraries(tst_moteur PRIVATE panacee_moteur Qt6::Test)
add_test(NAME moteur COMMAND tst_moteur)
add_executable(tst_dico tests/tst_dico.cpp)
target_link_libraries(tst_dico PRIVATE panacee_dico Qt6::Test)
add_test(NAME dico COMMAND tst_dico)
add_executable(tst_style tests/tst_style.cpp)
target_link_libraries(tst_style PRIVATE panacee_style panacee_moteur Qt6::Test)
add_test(NAME style COMMAND tst_style)
