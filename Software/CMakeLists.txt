cmake_minimum_required(VERSION 3.16)
cmake_policy(SET CMP0167 NEW)
project(OmniPlexus VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(ARDUINO_LIBRARY_PATH "$ENV{HOME}/Arduino/libraries/Opx/src")
set(PREVIOUS_GENERATED_CONFIG "")

find_package(Boost REQUIRED COMPONENTS system)

find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Discover all device YAML files in manifests/
file(GLOB DEVICE_MANIFEST_FILES CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/manifests/*.yaml"
        "${CMAKE_SOURCE_DIR}/manifests/*.yml")

# Derive per-device output paths from YAML filenames (new structure)
set(ALL_DEVICE_OUTPUTS "")
foreach(DEVICE_MANIFEST ${DEVICE_MANIFEST_FILES})
    get_filename_component(DEVICE_NAME ${DEVICE_MANIFEST} NAME_WE)
    list(APPEND ALL_DEVICE_OUTPUTS
            "${CMAKE_SOURCE_DIR}/autogen/shared/devices/${DEVICE_NAME}/${DEVICE_NAME}Controller.h"
            "${CMAKE_SOURCE_DIR}/autogen/embedded/devices/${DEVICE_NAME}/${DEVICE_NAME}RegisterAll.h"
            "${CMAKE_SOURCE_DIR}/autogen/embedded/devices/${DEVICE_NAME}/${DEVICE_NAME}Register.h"
    )
endforeach()

set(ALL_SHARED_OUTPUTS
        "${CMAKE_SOURCE_DIR}/autogen/shared/CommandTypes.h"
        "${CMAKE_SOURCE_DIR}/autogen/shared/CommandPacker.h"
        "${CMAKE_SOURCE_DIR}/autogen/shared/GeneratedConfig.h"
        "${CMAKE_SOURCE_DIR}/autogen/shared/OpxDevices.h"
        "${CMAKE_SOURCE_DIR}/src/autogen/pc/CommandRegistry.cpp"
)

set(ALL_EMBEDDED_OUTPUTS
        "${CMAKE_SOURCE_DIR}/autogen/embedded/TelemetrySourceIDs.h"
        "${CMAKE_SOURCE_DIR}/autogen/embedded/SettingIDs.h"
)

set(ALL_PC_OUTPUTS
        "${CMAKE_SOURCE_DIR}/autogen/pc/DeviceManifest.h"
)

add_custom_command(
        OUTPUT
        ${ALL_SHARED_OUTPUTS}
        ${ALL_EMBEDDED_OUTPUTS}
        ${ALL_PC_OUTPUTS}
        ${ALL_DEVICE_OUTPUTS}
        COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_SOURCE_DIR}/tools/CommandGenerator/generate.py
        ${CMAKE_SOURCE_DIR}/manifests/
        ${CMAKE_SOURCE_DIR}/autogen/
        ${CMAKE_SOURCE_DIR}/src/autogen/pc/
        DEPENDS
        ${DEVICE_MANIFEST_FILES}
        ${CMAKE_SOURCE_DIR}/tools/CommandGenerator/generate.py
        COMMENT "Generating files for all devices..."
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/tools/CommandGenerator
)

add_custom_target(GenerateCommands ALL
        DEPENDS
        ${ALL_SHARED_OUTPUTS}
        ${ALL_EMBEDDED_OUTPUTS}
        ${ALL_PC_OUTPUTS}
        ${ALL_DEVICE_OUTPUTS}
)

add_library(OmniPlexus
        src/pc/OpxSession.cpp
        src/pc/transport/serial/PcSerialTransport.cpp
        src/pc/transport/tcp/PcTcpTransport.cpp
        src/pc/transport/http/PcHttpTransport.cpp
        src/embedded/OpxDevice.cpp
        src/autogen/pc/CommandRegistry.cpp
        include/opx/embedded/transport/http/types.h
)

if(WIN32)
  target_compile_definitions(OmniPlexus PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
endif()

add_custom_target(SyncArduinoLibrary
        COMMAND ${CMAKE_COMMAND} -E rm -rf
        ${ARDUINO_LIBRARY_PATH}/opx

        COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/include/opx
        ${ARDUINO_LIBRARY_PATH}/opx

        COMMAND ${CMAKE_COMMAND} -E rm -rf
        ${ARDUINO_LIBRARY_PATH}/autogen

        COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/autogen
        ${ARDUINO_LIBRARY_PATH}/autogen

        COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_SOURCE_DIR}/src/embedded/OpxDevice.cpp
        ${ARDUINO_LIBRARY_PATH}/OpxDevice.cpp

        COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_SOURCE_DIR}/src/arduino/Opx.h
        ${ARDUINO_LIBRARY_PATH}/Opx.h

        COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_SOURCE_DIR}/src/arduino/Opx.cpp
        ${ARDUINO_LIBRARY_PATH}/Opx.cpp

        COMMENT "Syncing OmniPlexus headers to Arduino library..."
)

add_dependencies(SyncArduinoLibrary OmniPlexus GenerateCommands)

target_include_directories(OmniPlexus PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_include_directories(OmniPlexus PRIVATE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/external/httplib>
)
target_link_libraries(OmniPlexus PUBLIC Boost::system)

# Library should wait for generator to finish first
add_dependencies(OmniPlexus GenerateCommands)

#add_executable(SmartDrive_Test_BinaryEncoder
##        tests/protocol/test_binary_encoder.cpp
#)
#
#add_executable(SmartDrive_Test_Command
##        tests/test_command_registry.cpp
#)

add_executable(OmniPlexus_Test_SerialTransport
#        tests/transport/test_serial_transport.cpp
#        tests/transport/serial_round_trip.cpp
#        tests/transport/serial_receive_single.cpp
#        tests/transport/serial_receive_multithreaded.cpp
#        tests/transport/serial_command_response.cpp
#        tests/transport/serial_telemetry_receive.cpp
#        tests/transport/http/send_command.cpp
#        tests/transport/http/receive_telemetry.cpp
        # tests/transport/wifi/send_command.cpp
        # tests/test_symmetry.cpp
        tests/test_stub.cpp
)

#target_link_libraries(SmartDrive_Test_BinaryEncoder PRIVATE SmartDrive)
#target_link_libraries(SmartDrive_Test_Command PRIVATE SmartDrive)
target_link_libraries(OmniPlexus_Test_SerialTransport PRIVATE OmniPlexus)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

install(TARGETS OmniPlexus
        EXPORT OmniPlexusTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

install(DIRECTORY include/opx
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

install(DIRECTORY autogen/shared
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/autogen
)

install(DIRECTORY autogen/pc
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/autogen
)

install(EXPORT OmniPlexusTargets
        FILE OmniPlexusConfig.cmake
        NAMESPACE OmniPlexus::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/OmniPlexus
)