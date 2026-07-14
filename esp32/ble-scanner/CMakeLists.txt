cmake_minimum_required(VERSION 3.16)

project(ble-scanner C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)


set(DBUS_XML_FILE "${CMAKE_CURRENT_SOURCE_DIR}/bluez-dbus.xml")
set(GEN_HEADER "${CMAKE_CURRENT_BINARY_DIR}/bluez-generated.h")
set(GEN_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/bluez-generated.c")


add_compile_definitions(_DEFAULT_SOURCE _GNU_SOURCE)

find_package(PkgConfig REQUIRED)

pkg_check_modules(GLIB REQUIRED IMPORTED_TARGET glib-2.0 gio-2.0)

# Locate the system's gdbus-codegen tool built into glib
find_program(GDBUS_CODEGEN gdbus-codegen REQUIRED)


# Instruct CMake to run the generator command automatically
execute_process(
    # OUTPUT "${GEN_HEADER} ${GEN_SOURCE}"
    COMMAND ${GDBUS_CODEGEN}
            --interface-prefix org.bluez
            --c-namespace Bluez
            --c-generate-object-manager 
            --annotate "org.bluez.GattCharacteristic1.ReadValue()[value]" org.gtk.GDBus.C.ForceGVariant true
            --annotate "org.bluez.GattCharacteristic1:Value" org.gtk.GDBus.C.ForceGVariant true
            --generate-c-code bluez-generated
            ${DBUS_XML_FILE}
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
)



add_executable(
    ble-scanner
    src/main.c
    src/ble_gatt_client.c
    ${GEN_SOURCE}
)

target_include_directories(
    ble-scanner
    PRIVATE
        ${CMAKE_CURRENT_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${GLIB_INCLUDE_DIRS}
)

target_link_directories(
    ble-scanner
    PRIVATE
        ${GLIB_LIBRARY_DIRS}
)

# target_link_libraries(
#     ble-scanner
#     PRIVATE
#         ${DBUS_LIBRARIES}
#         ${GLIB_LIBRARIES}
# )

target_link_libraries(
    ble-scanner
    PRIVATE 
        PkgConfig::GLIB
)