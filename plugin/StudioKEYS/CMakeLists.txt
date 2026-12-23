cmake_minimum_required(VERSION 3.14)
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
# The StudioKEYS companion, its SMK-37 surface and UI (Hügelton Instruments: the GPL engine).
project(StudioKEYS VERSION 1.1.11)

if(NOT DEFINED IPLUG2_DIR)
  set(IPLUG2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/iPlug2" CACHE PATH "iPlug2 root directory")
endif()

include(${IPLUG2_DIR}/iPlug2.cmake)
find_package(iPlug2 REQUIRED)

set(SK_HOST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../host")
set(SK_FW_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/src")
set(SK_GEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../build/gen")
set(SK_INFEKT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../vendor/infekt")
set(SK_VA_DIR "${SK_INFEKT_DIR}/engine")

option(STUDIOKEYS_BUILD_APP "Build standalone APP (needs full Xcode.app ibtool on macOS)" OFF)
if(APPLE AND NOT STUDIOKEYS_BUILD_APP)
  # CLT ships a stub ibtool that answers --help but cannot compile nibs.
  # Only auto-enable when a real Xcode.app is present.
  if(EXISTS "/Applications/Xcode.app/Contents/Developer/usr/bin/ibtool")
    set(STUDIOKEYS_BUILD_APP ON CACHE BOOL "Build standalone APP (needs full Xcode.app ibtool on macOS)" FORCE)
  endif()
endif()

set(STUDIOKEYS_SOURCES
  StudioKEYS.cpp
  StudioKEYS.h
  MidiCables.h
  HostEngine.h
  LockSession.h
  Librarian.h
  ImportBay.h
  DeskParams.h
  PageInspector.h
  SampleSlotBay.h
  SkWav.h
  WavetableReader.h
  WavetableDesk.h
  SurfaceCard.h
  UsbMidiLink.h
  BayDrag.h
  PanelLayout.h
  SkMint.h
  SkPanelControls.h
  Fm6Desk.h
  VirusDesk.h
  EngineDeskUI.h
  SettingsDesk.h
  WheelDesk.h
  LofiDesk.h
  SampleDesk.h
  VoiceDesk.h
  TrioDesk.h
  GrainDesk.h
  PhysDesk.h
  NoiseDesk.h
  PatchOverlays.h
  FmxToDx7ConvertWindow.h
  FmxToDx7Converter.h
  MontageFmxImportWindow.h
  MontageFmxReader.h
  resources/resource.h
  resources/fonts/PlusJakartaSansRegular.c
  resources/fonts/PlusJakartaSansRegular.h
  resources/fonts/PlusJakartaSansMedium.c
  resources/fonts/PlusJakartaSansMedium.h
  resources/fonts/PlusJakartaSansSemiBold.c
  resources/fonts/PlusJakartaSansSemiBold.h
)

set(STUDIOKEYS_FORMATS VST3)
if(STUDIOKEYS_BUILD_APP)
  list(APPEND STUDIOKEYS_FORMATS APP)
  message(STATUS "StudioKEYS: APP format enabled")
else()
  message(STATUS "StudioKEYS: APP format skipped (no ibtool / STUDIOKEYS_BUILD_APP=OFF)")
endif()

set(STUDIOKEYS_LINK iPlug2::Extras::Synth)
set(STUDIOKEYS_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}")
if(EXISTS "${SK_INFEKT_DIR}/init_patch.h")
  list(APPEND STUDIOKEYS_INCLUDES "${SK_INFEKT_DIR}")
endif()

# The InfeKt VA engine (vendor/infekt/engine, GPL-3.0) behind host/sk_va.c: the desk's engine.
# Its own TUs, pinned float evaluation like tests/run_tests.sh; the firmware still builds ANALOG
# until SKM_INFECT is 1.
if(EXISTS "${SK_VA_DIR}/synth.c")
  message(STATUS "StudioKEYS: linking the VA engine from ${SK_VA_DIR}")
  add_library(sk_va STATIC
    "${SK_HOST_DIR}/sk_va.c"
    "${SK_VA_DIR}/synth.c" "${SK_VA_DIR}/sy_voice.c" "${SK_VA_DIR}/sy_tables.c"
    "${SK_VA_DIR}/sy_waves.c" "${SK_VA_DIR}/sy_dist_tab.c" "${SK_VA_DIR}/sy_arp_tab.c"
    "${SK_VA_DIR}/sy_hyb_lfow.c" "${SK_VA_DIR}/sy_fx.c" "${SK_VA_DIR}/sy_cln_rv.c")
  set_target_properties(sk_va PROPERTIES LINKER_LANGUAGE C)
  target_include_directories(sk_va PUBLIC "${SK_HOST_DIR}" "${SK_VA_DIR}")
  target_compile_options(sk_va PRIVATE -O2 -fno-fast-math -ffp-contract=off -w -DSY_I24_ONLY -DSY_NO_SOFTCLIP -DSY_UNI_CAP)
  if(NOT WIN32)
    target_link_libraries(sk_va PUBLIC m)
  endif()
  list(APPEND STUDIOKEYS_LINK sk_va)
endif()

if(EXISTS "${SK_HOST_DIR}/sk_host.c" AND EXISTS "${SK_HOST_DIR}/sk_host.h")
  message(STATUS "StudioKEYS: linking native host from ${SK_HOST_DIR}")
  add_library(sk_host STATIC "${SK_HOST_DIR}/sk_host.c")
  set_target_properties(sk_host PROPERTIES LINKER_LANGUAGE C)
  target_include_directories(sk_host PUBLIC
    "${SK_HOST_DIR}"
    "${SK_FW_SRC}"
    "${SK_GEN_DIR}"
  )
  target_compile_options(sk_host PRIVATE -O2 -ffp-contract=off -w)
  target_compile_definitions(sk_host PRIVATE VOICE_POOL=128 SKM_INFECT=1 SY_UNI_CAP)
  if(NOT WIN32)
    target_link_libraries(sk_host PUBLIC m)
  endif()
  list(APPEND STUDIOKEYS_LINK sk_host)
  list(APPEND STUDIOKEYS_INCLUDES "${SK_HOST_DIR}")
else()
  message(STATUS "StudioKEYS: host missing — building thin sk_host_stub.c")
  list(APPEND STUDIOKEYS_SOURCES sk_host_stub.c)
  # sk_host_stub.c includes sk_host.h from a vendored copy beside the stub.
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sk_host_stub_api.h")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/sk_host_stub_api.h"
                   "${CMAKE_CURRENT_BINARY_DIR}/sk_host.h" COPYONLY)
    list(APPEND STUDIOKEYS_INCLUDES "${CMAKE_CURRENT_BINARY_DIR}")
  endif()
endif()

# SKL/SKS SysEx constants (also available when only the stub is linked).
if(EXISTS "${SK_HOST_DIR}/sk_skl.h")
  configure_file("${SK_HOST_DIR}/sk_skl.h" "${CMAKE_CURRENT_BINARY_DIR}/sk_skl.h" COPYONLY)
  list(APPEND STUDIOKEYS_INCLUDES "${CMAKE_CURRENT_BINARY_DIR}")
endif()
if(EXISTS "${SK_HOST_DIR}/sk_sks.h")
  configure_file("${SK_HOST_DIR}/sk_sks.h" "${CMAKE_CURRENT_BINARY_DIR}/sk_sks.h" COPYONLY)
  list(APPEND STUDIOKEYS_INCLUDES "${CMAKE_CURRENT_BINARY_DIR}")
endif()

iplug_add_plugin(${PROJECT_NAME}
  SOURCES
    ${STUDIOKEYS_SOURCES}
  RESOURCES
    resources/fonts/PlusJakartaSans-Regular.ttf
    resources/fonts/PlusJakartaSans-Medium.ttf
    resources/fonts/PlusJakartaSans-SemiBold.ttf
  FORMATS
    ${STUDIOKEYS_FORMATS}
  LINK
    ${STUDIOKEYS_LINK}
)

foreach(_tgt ${PROJECT_NAME} ${PROJECT_NAME}-vst3 ${PROJECT_NAME}-app ${PROJECT_NAME}-object)
  if(TARGET ${_tgt})
    target_include_directories(${_tgt} PRIVATE ${STUDIOKEYS_INCLUDES})
    target_compile_definitions(${_tgt} PRIVATE "DEFAULT_FONT=\"PlusJakartaSans-Regular\"")
    if(APPLE)
      target_link_libraries(${_tgt} PRIVATE "-framework CoreMIDI" "-framework CoreFoundation")
    endif()
  endif()
endforeach()

# Linker-adhoc sign omits Resources; Ableton then fails with
# "code has no resources but signature indicates they must be present".
# iPlug copies to ~/Library after link — resign BOTH the build out bundle and the
# installed copy (copy runs before this POST_BUILD in practice on some gens).
if(APPLE)
  set(_SK_VST3_INSTALL "$ENV{HOME}/Library/Audio/Plug-Ins/VST3/StudioKEYS.vst3")
  if(TARGET ${PROJECT_NAME}-vst3)
    add_custom_command(TARGET ${PROJECT_NAME}-vst3 POST_BUILD
      COMMAND codesign --force --deep --sign - --timestamp=none "$<TARGET_BUNDLE_DIR:${PROJECT_NAME}-vst3>"
      COMMAND ${CMAKE_COMMAND} -E copy_directory
              "$<TARGET_BUNDLE_DIR:${PROJECT_NAME}-vst3>" "${_SK_VST3_INSTALL}"
      COMMAND codesign --force --deep --sign - --timestamp=none "${_SK_VST3_INSTALL}"
      COMMAND ${CMAKE_COMMAND} -E echo "[StudioKEYS] codesign+install OK ${_SK_VST3_INSTALL}"
      VERBATIM)
  endif()
  if(TARGET ${PROJECT_NAME}-app)
    add_custom_command(TARGET ${PROJECT_NAME}-app POST_BUILD
      COMMAND codesign --force --deep --sign - --timestamp=none "$<TARGET_BUNDLE_DIR:${PROJECT_NAME}-app>"
      COMMAND ${CMAKE_COMMAND} -E echo "[StudioKEYS] codesign adhoc OK $<TARGET_BUNDLE_DIR:${PROJECT_NAME}-app>"
      VERBATIM)
  endif()
endif()

# Keep PageInspector.h in sync with firmware PAGES[] when regenerating.
add_custom_target(sk_pages_gen
  COMMAND ${CMAKE_COMMAND} -E env python3 "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/gen_page_inspector.py"
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../.."
  COMMENT "Regenerate PageInspector.h from firmware PAGES[]"
)
