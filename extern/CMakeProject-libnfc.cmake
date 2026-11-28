if(NOT WITH_NFC)
  return()
endif()

set(NFC_DIR "${SM_EXTERN_DIR}/libnfc")
set(NFC_CONFIG_DIR "${CMAKE_CURRENT_BINARY_DIR}/libnfc-config")

set(NFC_SRC
  libnfc/nfc.c
  libnfc/nfc-device.c
  libnfc/nfc-emulation.c
  libnfc/nfc-internal.c
  libnfc/conf.c
  libnfc/iso14443-subr.c
  libnfc/mirror-subr.c
  libnfc/target-subr.c
  libnfc/log.c
  libnfc/chips/pn53x.c
  libnfc/buses/usbbus.c
)

set(NFC_DRIVERS acr122_usb acr122s arygon pn532_uart pn53x_usb)

if(LINUX)
  list(APPEND NFC_DRIVERS pn532_i2c pn532_spi)
  list(APPEND NFC_SRC libnfc/buses/i2c.c libnfc/buses/spi.c)
endif()

if(WIN32)
  list(APPEND NFC_SRC
    contrib/win32/stdlib.c
    contrib/win32/libnfc/buses/uart.c
    contrib/win32/libnfc/log-internal.c
  )

  set(NFC_CONFIG_TEMPLATE config_windows.h.cmake)
else()
  list(APPEND NFC_SRC libnfc/buses/uart.c libnfc/log-internal.c)
  set(NFC_CONFIG_TEMPLATE config_posix.h.cmake)
endif()

foreach(driver IN LISTS NFC_DRIVERS)
  list(APPEND NFC_SRC "libnfc/drivers/${driver}.c")
endforeach()

list(TRANSFORM NFC_SRC PREPEND "${NFC_DIR}/")

function(configure_libnfc)
  set(PACKAGE_NAME "libnfc")
  set(PACKAGE_VERSION "1.8.0")
  set(PACKAGE_STRING "${PACKAGE_NAME} ${PACKAGE_VERSION}")

  if(WIN32)
    set(LIBNFC_SYSCONFDIR "./config" CACHE PATH "libnfc configuration directory")
  else()
    set(LIBNFC_SYSTEM_CONFIG_DIR "/etc" CACHE PATH "libnfc system configuration root")
    set(SYSCONFDIR "${LIBNFC_SYSTEM_CONFIG_DIR}")
    set(_XOPEN_SOURCE 600)
  endif()

  configure_file("${NFC_DIR}/cmake/${NFC_CONFIG_TEMPLATE}"
                 "${NFC_CONFIG_DIR}/config.h")
endfunction()

configure_libnfc()
add_library(nfc STATIC ${NFC_SRC})
set_property(TARGET nfc PROPERTY FOLDER "External Libraries")
set_property(TARGET nfc PROPERTY C_STANDARD 99)
disable_project_warnings(nfc)

target_include_directories(nfc PUBLIC "${NFC_DIR}/include")

target_include_directories(nfc PRIVATE
  "${NFC_CONFIG_DIR}"
  "${NFC_DIR}"
  "${NFC_DIR}/libnfc"
  "${NFC_DIR}/libnfc/buses"
  "${NFC_DIR}/libnfc/chips"
)

target_compile_definitions(nfc PRIVATE HAVE_CONFIG_H LOG ENVVARS CONFFILES)

foreach(driver IN LISTS NFC_DRIVERS)
  string(TOUPPER "${driver}" driver_define)
  target_compile_definitions(nfc PRIVATE "DRIVER_${driver_define}_ENABLED")
endforeach()

target_link_libraries(nfc PRIVATE usb-1.0)

if(WIN32)
  target_include_directories(nfc PRIVATE "${NFC_DIR}/contrib/win32")
  target_compile_definitions(nfc PUBLIC _WINDLL)

  target_compile_definitions(nfc PRIVATE _CRT_SECURE_NO_WARNINGS
                                         _CRT_NONSTDC_NO_DEPRECATE)

  target_link_libraries(nfc PRIVATE ws2_32)
endif()
