cmake_minimum_required(VERSION 3.18)

if(DEFINED ENV{VITASDK} AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake"
      CACHE FILEPATH "VitaSDK CMake toolchain")
endif()

project(vitashelflauncher C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Generated into the build tree so the build key never reaches compiler argv.
# Untrusted builds leave these empty and compile the dev placeholder endpoint.
set(VP_IMAGE_SERVICE_URL "$ENV{VP_IMAGE_SERVICE_URL}")
if(VP_IMAGE_SERVICE_URL STREQUAL "")
  set(VP_IMAGE_SERVICE_URL "https://images.example.invalid/image")
elseif(NOT VP_IMAGE_SERVICE_URL MATCHES "^https://[A-Za-z0-9._~:/?&=+%,@-]+$")
  message(FATAL_ERROR "VP_IMAGE_SERVICE_URL must be an HTTPS URL without quotes or whitespace")
endif()
set(VP_IMAGE_SERVICE_KEY_ID "$ENV{VP_IMAGE_SERVICE_KEY_ID}")
set(VP_IMAGE_SERVICE_KEY "$ENV{VP_IMAGE_SERVICE_KEY}")
if(NOT VP_IMAGE_SERVICE_KEY_ID MATCHES "^[A-Za-z0-9_-]*$" OR
   NOT VP_IMAGE_SERVICE_KEY MATCHES "^[A-Za-z0-9_-]*$")
  message(FATAL_ERROR "VP_IMAGE_SERVICE_KEY_ID and VP_IMAGE_SERVICE_KEY must be alphanumeric, '-' or '_'")
endif()
configure_file(image_service_build.h.in image_service_build.h @ONLY)

add_library(vitashelflauncher_core src/core/vitashelflauncher.c src/core/vita_titles.c src/core/vita_stores.c src/core/integrations.c src/core/library_preferences.c src/core/image_service_auth.c src/core/savestates.c src/core/image_batch.c)
target_include_directories(vitashelflauncher_core PUBLIC include PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_options(vitashelflauncher_core PRIVATE -Wall -Wextra -Werror)

if(DEFINED ENV{VITASDK})
  include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
  set(VITA_APP_NAME "VitaShelf Launcher")
  set(VITA_TITLEID "VSHELF001")
  set(VP_RELEASE_TAG "$ENV{VP_RELEASE_TAG}" CACHE STRING "Release tag (vX.Y.Z) used to derive the Vita display version")
  set(VP_VITA_VERSION "$ENV{VP_VITA_VERSION}" CACHE STRING "Vita display version XX.YY override")
  set(VITA_DISPLAY_VERSION "01.00")
  set(VP_APP_VERSION "${VITA_DISPLAY_VERSION}")
  if(NOT VP_VITA_VERSION STREQUAL "")
    if(NOT VP_VITA_VERSION MATCHES "^[0-9][0-9]\.[0-9][0-9]$")
      message(FATAL_ERROR "VP_VITA_VERSION must match XX.YY")
    endif()
    set(VITA_DISPLAY_VERSION "${VP_VITA_VERSION}")
    set(VP_APP_VERSION "${VITA_DISPLAY_VERSION}")
  endif()
  if(NOT VP_RELEASE_TAG STREQUAL "")
    if(NOT VP_RELEASE_TAG MATCHES "^v([0-9]+)\.([0-9]+)\.([0-9]+)$")
      message(FATAL_ERROR "VP_RELEASE_TAG must match vX.Y.Z")
    endif()
    string(REGEX REPLACE "^v([0-9]+)\.([0-9]+)\.([0-9]+)$" "\\1" VP_RELEASE_MAJOR "${VP_RELEASE_TAG}")
    string(REGEX REPLACE "^v([0-9]+)\.([0-9]+)\.([0-9]+)$" "\\2" VP_RELEASE_MINOR "${VP_RELEASE_TAG}")
    if(VP_RELEASE_MAJOR LESS 0 OR VP_RELEASE_MAJOR GREATER 99 OR VP_RELEASE_MINOR LESS 0 OR VP_RELEASE_MINOR GREATER 99)
      message(FATAL_ERROR "VP_RELEASE_TAG major/minor must fit Vita APP_VER XX.YY")
    endif()
    if(VP_RELEASE_MAJOR LESS 10)
      set(VP_RELEASE_MAJOR "0${VP_RELEASE_MAJOR}")
    endif()
    if(VP_RELEASE_MINOR LESS 10)
      set(VP_RELEASE_MINOR "0${VP_RELEASE_MINOR}")
    endif()
    set(VITA_DISPLAY_VERSION "${VP_RELEASE_MAJOR}.${VP_RELEASE_MINOR}")
    set(VP_APP_VERSION "${VP_RELEASE_TAG}")
  endif()

  add_executable(vitashelflauncher
    src/core/update.c
    src/vita/updater.c
    src/core/i18n.c
    src/vita/main.c
    src/vita/local_library.c
    src/vita/rom_folders.c
    src/vita/catalog_cache.c
    src/vita/ui_audio.c
    src/vita/ui_text.c
    src/vita/ui_backdrop.c
    src/vita/ui_presentation.c
    src/vita/ui_renderer.c
    src/vita/vita_backend.c
    src/vita/savestate_store.c
    src/vita/native_save_store.c
    src/vita/native_save_archive.c
    src/vita/savestate_http.c
    src/vita/savestate_session.c
    src/vita/savestate_sync.c
    src/vita/inet_pton_compat.c
    src/vita/image_service.c
    src/vita/image_batch_transport.c)
  target_include_directories(vitashelflauncher PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
  target_compile_definitions(vitashelflauncher PRIVATE VP_APP_VERSION="${VP_APP_VERSION}")
  if("$ENV{VP_UPDATE_PREVIEW}" STREQUAL "1")
    message(STATUS "Update preview enabled: sample notes, no installation")
    target_compile_definitions(vitashelflauncher PRIVATE VP_UPDATE_PREVIEW=1)
  endif()
  # Catch large automatic buffers before they can exhaust a Vita thread stack.
  target_compile_options(vitashelflauncher PRIVATE -Werror=frame-larger-than=16384)
  # Keep DNS names out of curl's IP-only TLS path when Vita inet_pton returns -1.
  target_link_options(vitashelflauncher PRIVATE "LINKER:--wrap=inet_pton")
  # Leave room for vita-elf-create to append SCE metadata before the data segment.
  target_link_options(vitashelflauncher PRIVATE "LINKER:--defsym=__sce_headroom=0x1000")
  target_link_libraries(vitashelflauncher vitashelflauncher_core vita2d freetype png jpeg curl zip z zstd bz2 lzma ssl crypto m pthread
    SceCtrl_stub SceTouch_stub SceDisplay_stub SceGxm_stub SceLibKernel_stub SceAppMgr_stub SceCommonDialog_stub SceIme_stub
    ScePgf_stub SceIofilemgr_stub SceNet_stub SceNetCtl_stub SceSsl_stub SceSysmodule_stub SceAudio_stub
    ScePromoterUtil_stub_weak SceRtc_stub ScePower_stub SceProcessmgr_stub)
  configure_file("$ENV{VITASDK}/arm-vita-eabi/ssl/openssl.cnf"
    "${CMAKE_CURRENT_BINARY_DIR}/openssl.cnf" COPYONLY)
  vita_create_self(eboot.bin vitashelflauncher UNSAFE)
  # Limit simultaneous X509 objects on Vita. Recheck both GitHub and
  # release-assets.githubusercontent.com when their issuer chains change.
  set(UPDATE_CA "${CMAKE_CURRENT_BINARY_DIR}/update-ca.pem")
  set(update_roots "")
  foreach(root IN ITEMS Sectigo_Public_Server_Authentication_Root_E46
                        Sectigo_Public_Server_Authentication_Root_R46
                        USERTrust_ECC_Certification_Authority
                        USERTrust_RSA_Certification_Authority
                        ISRG_Root_X1 ISRG_Root_X2)
    set(pem "/etc/ssl/certs/${root}.pem")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${pem}")
    file(READ "${pem}" cert)
    string(APPEND update_roots "${cert}\n")
  endforeach()
  file(WRITE "${UPDATE_CA}" "${update_roots}")
  add_executable(update_helper src/vita/update_helper.c)
  target_link_libraries(update_helper vitashelflauncher_core SceAppMgr_stub SceSysmodule_stub ScePromoterUtil_stub_weak)
  vita_create_self(updater.self update_helper UNSAFE)
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/updater.sfo"
    COMMAND vita-mksfoex -s TITLE_ID=VSHELFUPD -s APP_VER=01.00 "VitaShelf Updater" updater.sfo
    VERBATIM)
  add_custom_target(updater_metadata DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/updater.sfo")
  # VitaShell generated this header when installing our VSHELFUPD helper.
  # It belongs to the helper, never to the VSHELF001 launcher package.
  set(helper_head "${CMAKE_CURRENT_SOURCE_DIR}/assets/bin/VSHELFUPD-head.bin")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${helper_head}")
  file(SHA256 "${helper_head}" helper_head_sha256)
  if(NOT helper_head_sha256 STREQUAL "33aaa333eca57c615618468a51abed02312f090ae112a9bab2cbcd29c37e57ee")
    message(FATAL_ERROR "Unexpected VSHELFUPD package header")
  endif()
  # Explicit inventory: every mapped system needs both its original logo and banner.
  # Only runtime resources are packaged; source vectors and previews stay in the repo.
  set(VP_BLUEGLASS_LOGOS
    platform_nes platform_famicom platform_snes platform_gameboy platform_gba platform_nds
    platform_genesis platform_mastersystem platform_gamegear platform_psx platform_psp platform_vita
    platform_arcade platform_pce platform_atari2600 platform_wonderswan platform_homebrew platform_generic
    platform_dreamcast platform_n3ds platform_gamecube platform_ps2 platform_wii
    platform_gameboycolor platform_neogeo)
  set(VP_BLUEGLASS_UI emblem focus console_surface console_focus ui_library ui_home ui_store ui_settings ui_download
    ui_check ui_star ui_sync ui_key ui_folder ui_general ui_interface ui_storage ui_info ui_server ui_psx ui_romm ui_buttons)
  set(VP_BLUEGLASS_FILES)
  foreach(asset IN LISTS VP_BLUEGLASS_LOGOS)
    list(APPEND VP_BLUEGLASS_FILES
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/blueglass/logos/${asset}.png" "assets/blueglass/logos/${asset}.png")
    string(REPLACE "platform_" "header_" header "${asset}")
    list(APPEND VP_BLUEGLASS_FILES
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/blueglass/headers/${header}.png" "assets/blueglass/headers/${header}.png")
  endforeach()
  set(VP_WALLPAPERS dark-blue violet blue-waves light-blue)
  foreach(wallpaper IN LISTS VP_WALLPAPERS)
    list(APPEND VP_BLUEGLASS_FILES
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/blueglass/wallpapers/${wallpaper}.png" "assets/blueglass/wallpapers/${wallpaper}.png"
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/blueglass/wallpapers/wallpaper_${wallpaper}.png" "assets/blueglass/wallpapers/wallpaper_${wallpaper}.png")
  endforeach()
  foreach(asset IN LISTS VP_BLUEGLASS_UI)
    list(APPEND VP_BLUEGLASS_FILES
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/blueglass/ui/${asset}.png" "assets/blueglass/ui/${asset}.png")
  endforeach()
  foreach(weight Regular Medium SemiBold Bold)
    list(APPEND VP_BLUEGLASS_FILES
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/blueglass/fonts/Inter-${weight}.ttf" "assets/blueglass/fonts/Inter-${weight}.ttf")
  endforeach()
  vita_create_vpk(vitashelflauncher.vpk ${VITA_TITLEID} eboot.bin
    VERSION ${VITA_DISPLAY_VERSION}
     NAME ${VITA_APP_NAME}
     FILE ${CMAKE_CURRENT_SOURCE_DIR}/themes/default/theme.ini assets/default/theme.ini
             ${CMAKE_CURRENT_BINARY_DIR}/updater.self updater.self
             ${CMAKE_CURRENT_BINARY_DIR}/updater.sfo updater.sfo
             ${helper_head} updater-head.bin
             ${UPDATE_CA} update-ca.pem
             ${CMAKE_CURRENT_SOURCE_DIR}/assets/livearea/icon0.png sce_sys/icon0.png
             ${CMAKE_CURRENT_SOURCE_DIR}/assets/livearea/template.xml sce_sys/livearea/contents/template.xml
             ${CMAKE_CURRENT_SOURCE_DIR}/assets/livearea/startup.png sce_sys/livearea/contents/startup.png
             ${CMAKE_CURRENT_SOURCE_DIR}/assets/livearea/bg0.png sce_sys/livearea/contents/bg0.png
             ${CMAKE_CURRENT_SOURCE_DIR}/assets/livearea/NOTICE.md assets/licenses/App-icon-NOTICE.md
            ${CMAKE_CURRENT_BINARY_DIR}/openssl.cnf openssl.cnf
             ${CMAKE_CURRENT_SOURCE_DIR}/assets/bin/psp/vitashelf.prx psp/vitashelf.prx
             ${CMAKE_CURRENT_SOURCE_DIR}/assets/bin/psp/LICENSE.txt assets/licenses/VitaShelfLauncher-PSPBoot-LICENSE.txt
             ${CMAKE_CURRENT_SOURCE_DIR}/assets/bin/psp/THIRD_PARTY_NOTICES.txt assets/licenses/VitaShelfLauncher-PSPBoot-THIRD_PARTY_NOTICES.txt
             ${CMAKE_CURRENT_SOURCE_DIR}/assets/bin/psp/provenance.json assets/licenses/VitaShelfLauncher-PSPBoot-provenance.json
              ${CMAKE_CURRENT_SOURCE_DIR}/assets/blueglass/wallpapers/provenance.json assets/licenses/Wallpaper-provenance.json
             ${CMAKE_CURRENT_SOURCE_DIR}/assets/blueglass/fonts/OFL.txt assets/blueglass/fonts/OFL.txt
             ${CMAKE_CURRENT_SOURCE_DIR}/assets/blueglass/sources/Carbon-README.txt assets/licenses/Carbon-README.txt
              ${CMAKE_CURRENT_SOURCE_DIR}/assets/blueglass/NOTICE.md assets/licenses/Blueglass-NOTICE.md
              ${CMAKE_CURRENT_SOURCE_DIR}/assets/blueglass/sources/RomM-AGPL-3.0.txt assets/licenses/RomM-AGPL-3.0.txt
              ${CMAKE_CURRENT_SOURCE_DIR}/assets/blueglass/sources/romm-isotipo.svg assets/licenses/romm-isotipo.svg
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/audio/NOTICE.md assets/licenses/Audio-NOTICE.md
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/audio/01-navegacion-alternativa.wav assets/audio/01-navegacion-alternativa.wav
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/audio/02-cambio-tab.wav assets/audio/02-cambio-tab.wav
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/audio/03-entrar.wav assets/audio/03-entrar.wav
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/audio/04-volver-salir.wav assets/audio/04-volver-salir.wav
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/audio/05-iniciar-descarga.wav assets/audio/05-iniciar-descarga.wav
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/audio/06-descarga-completa.wav assets/audio/06-descarga-completa.wav
             ${VP_BLUEGLASS_FILES})
  add_dependencies(vitashelflauncher.vpk-vpk updater.self-self updater_metadata)
else()
  message(STATUS "VITASDK not set: only vitashelflauncher_core is configured")
endif()
