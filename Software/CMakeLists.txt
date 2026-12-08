cmake_minimum_required(VERSION 3.16)
cmake_policy(SET CMP0167 NEW)
project(OmniPlexus VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(ARDUINO_LIBRARY_PATH "$ENV{HOME}/Arduino/libraries/Opx/src")
set(PREVIOUS_GENERATED_CONFIG "")

find_package(Boost REQUIRED COMPONENTS system)

# ── Python for the code generator ────────────────────────────────────────────
# The generator runs during the build, so the Python CMake picks must have the
# packages from tools/requirements.txt. Prefer the tools/venv virtual
# environment when it exists; a -DPython3_EXECUTABLE=... from the user always
# wins. Paths shown in messages are relative to Software/.
set(OPX_TOOLS_VENV_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/venv")
if(WIN32)
  set(OPX_TOOLS_VENV_PYTHON "${OPX_TOOLS_VENV_DIR}/Scripts/python.exe")
  set(OPX_TOOLS_VENV_PYTHON_REL [=[tools\venv\Scripts\python.exe]=])
  set(OPX_TOOLS_VENV_PIP [=[tools\venv\Scripts\pip]=])
  set(OPX_TOOLS_REQUIREMENTS_REL [=[tools\requirements.txt]=])
  set(OPX_VENV_REMOVE_COMMAND [=[  Remove-Item -Recurse -Force tools\venv]=])
  set(OPX_VENV_CREATE_COMMANDS [=[  py -m venv tools\venv
  tools\venv\Scripts\pip install -r tools\requirements.txt]=])
  set(OPX_SHELL_NAME "PowerShell")
  set(OPX_RUN_PREFIX "& ") # PowerShell needs & to run a quoted path
else()
  set(OPX_TOOLS_VENV_PYTHON "${OPX_TOOLS_VENV_DIR}/bin/python3")
  set(OPX_TOOLS_VENV_PYTHON_REL "tools/venv/bin/python3")
  set(OPX_TOOLS_VENV_PIP "tools/venv/bin/pip")
  set(OPX_TOOLS_REQUIREMENTS_REL "tools/requirements.txt")
  set(OPX_VENV_REMOVE_COMMAND "  rm -rf tools/venv")
  set(OPX_VENV_CREATE_COMMANDS "  python3 -m venv tools/venv
  tools/venv/bin/pip install -r tools/requirements.txt")
  set(OPX_SHELL_NAME "a terminal")
  set(OPX_RUN_PREFIX "")
endif()

# Stops configuration with instructions for recreating tools/venv. The
# arguments are joined into the reason text.
function(opx_fail_recreate_tools_venv)
  string(CONCAT reason ${ARGV})
  message(FATAL_ERROR
    "The Python virtual environment in tools/venv cannot be used: ${reason}.\n"
    "This happens after a system Python upgrade: a venv only works with the "
    "Python version that created it.\n"
    "Recreate it. Run these in ${OPX_SHELL_NAME} from the Software/ folder "
    "(all paths are relative to Software/):\n"
    "${OPX_VENV_REMOVE_COMMAND}\n"
    "${OPX_VENV_CREATE_COMMANDS}\n"
    "Then delete the CMake cache (CMakeCache.txt in your build folder) and "
    "configure again.")
endfunction()

# Python version the venv was created with, from tools/venv/pyvenv.cfg.
set(OPX_TOOLS_VENV_VERSION "")
set(OPX_TOOLS_VENV_VERSION_MM "")
if(EXISTS "${OPX_TOOLS_VENV_DIR}/pyvenv.cfg")
  file(STRINGS "${OPX_TOOLS_VENV_DIR}/pyvenv.cfg" _opx_venv_cfg_version
       REGEX "^[ \t]*version(_info)?[ \t]*=")
  if(_opx_venv_cfg_version MATCHES "=[ \t]*([0-9]+)\\.([0-9]+)(\\.[0-9]+)?")
    set(OPX_TOOLS_VENV_VERSION
        "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}${CMAKE_MATCH_3}")
    set(OPX_TOOLS_VENV_VERSION_MM "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}")
  endif()
endif()

if(NOT DEFINED Python3_EXECUTABLE)
  if(EXISTS "${OPX_TOOLS_VENV_PYTHON}")
    set(Python3_EXECUTABLE "${OPX_TOOLS_VENV_PYTHON}")
    message(STATUS "OmniPlexus: using the tools/venv Python for the code "
                   "generator: ${OPX_TOOLS_VENV_PYTHON}")
  elseif(EXISTS "${OPX_TOOLS_VENV_DIR}/pyvenv.cfg")
    # The venv is there but its interpreter is gone (e.g. removed by a system
    # Python upgrade).
    if(NOT "${OPX_TOOLS_VENV_VERSION}" STREQUAL "")
      opx_fail_recreate_tools_venv(
        "it was created with Python ${OPX_TOOLS_VENV_VERSION}, but its "
        "interpreter (${OPX_TOOLS_VENV_PYTHON_REL}) no longer exists")
    else()
      opx_fail_recreate_tools_venv(
        "its interpreter (${OPX_TOOLS_VENV_PYTHON_REL}) no longer exists")
    endif()
  endif()
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Is the chosen Python the tools/venv one? Also true when the user passed
# -DPython3_EXECUTABLE pointing into tools/venv. Compares the environment
# folder (two levels above the executable) without resolving symlinks,
# because a venv's python is usually a symlink to the system Python.
set(OPX_USING_TOOLS_VENV FALSE)
file(TO_CMAKE_PATH "${Python3_EXECUTABLE}" _opx_python_path)
get_filename_component(_opx_python_env "${_opx_python_path}" DIRECTORY)
get_filename_component(_opx_python_env "${_opx_python_env}" DIRECTORY)
get_filename_component(_opx_python_env "${_opx_python_env}" ABSOLUTE)
get_filename_component(_opx_venv_dir "${OPX_TOOLS_VENV_DIR}" ABSOLUTE)
if(WIN32)
  string(TOLOWER "${_opx_python_env}" _opx_python_env)
  string(TOLOWER "${_opx_venv_dir}" _opx_venv_dir)
endif()
if("${_opx_python_env}" STREQUAL "${_opx_venv_dir}")
  set(OPX_USING_TOOLS_VENV TRUE)
endif()
file(TO_NATIVE_PATH "${Python3_EXECUTABLE}" _opx_python_native)

# 1. The venv must match the Python version it was created with.
set(_opx_python_mm "${Python3_VERSION_MAJOR}.${Python3_VERSION_MINOR}")
if(OPX_USING_TOOLS_VENV
   AND NOT "${OPX_TOOLS_VENV_VERSION_MM}" STREQUAL ""
   AND NOT "${OPX_TOOLS_VENV_VERSION_MM}" STREQUAL "${_opx_python_mm}")
  opx_fail_recreate_tools_venv(
    "it was created with Python ${OPX_TOOLS_VENV_VERSION}, but its "
    "interpreter now runs Python ${Python3_VERSION}")
endif()

# 2. pyyaml is required: the generator reads the YAML manifests.
execute_process(
  COMMAND "${Python3_EXECUTABLE}" -c "import yaml"
  RESULT_VARIABLE _opx_yaml_result
  OUTPUT_QUIET ERROR_QUIET)
if(NOT _opx_yaml_result EQUAL 0)
  if(OPX_USING_TOOLS_VENV)
    message(FATAL_ERROR
      "The code generator needs the Python package pyyaml, but the Python "
      "CMake chose cannot import it.\n"
      "Python used: ${_opx_python_native} (Python ${Python3_VERSION}, the "
      "tools/venv virtual environment)\n"
      "Install the tool dependencies into the venv. Run this in "
      "${OPX_SHELL_NAME} from the Software/ folder (paths are relative to "
      "Software/):\n"
      "  ${OPX_TOOLS_VENV_PIP} install -r ${OPX_TOOLS_REQUIREMENTS_REL}\n"
      "Then configure again.")
  else()
    message(FATAL_ERROR
      "The code generator needs the Python package pyyaml, but the Python "
      "CMake chose cannot import it.\n"
      "Python used: ${_opx_python_native} (Python ${Python3_VERSION})\n"
      "Fix it in one of these ways:\n"
      "1. Recommended: create the tools/venv virtual environment, which CMake "
      "uses automatically. Run these in ${OPX_SHELL_NAME} from the Software/ "
      "folder (paths are relative to Software/):\n"
      "${OPX_VENV_CREATE_COMMANDS}\n"
      "Then delete the CMake cache (CMakeCache.txt in your build folder) "
      "and configure again.\n"
      "2. Install pyyaml into the Python above:\n"
      "  ${OPX_RUN_PREFIX}\"${_opx_python_native}\" -m pip install pyyaml\n"
      "Some Linux distributions block pip for the system Python; use "
      "option 1 if yours does.\n"
      "3. Point CMake at a Python that already has pyyaml:\n"
      "  cmake -DPython3_EXECUTABLE=<path to python> <source folder>")
  endif()
endif()

# 3. rich is optional: without it the generator prints plain text.
execute_process(
  COMMAND "${Python3_EXECUTABLE}" -c "import rich"
  RESULT_VARIABLE _opx_rich_result
  OUTPUT_QUIET ERROR_QUIET)
if(NOT _opx_rich_result EQUAL 0)
  if(OPX_USING_TOOLS_VENV)
    message(WARNING
      "The Python package rich is not installed in tools/venv. The code "
      "generator still works, but its output will be plain text without "
      "colours. For coloured output, run this in ${OPX_SHELL_NAME} from the "
      "Software/ folder (paths are relative to Software/):\n"
      "  ${OPX_TOOLS_VENV_PIP} install rich")
  else()
    message(WARNING
      "The Python package rich is not installed for ${_opx_python_native}. "
      "The code generator still works, but its output will be plain text "
      "without colours. For coloured output, run:\n"
      "  ${OPX_RUN_PREFIX}\"${_opx_python_native}\" -m pip install rich")
  endif()
endif()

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

# ── API documentation (optional) ─────────────────────────────────────────────
# `cmake --build <build folder> --target docs` runs Doxygen on docs/Doxyfile.
# Not part of ALL: it only runs when asked for.
find_package(Doxygen OPTIONAL_COMPONENTS dot)
if(DOXYGEN_FOUND)
  add_custom_target(docs
          COMMAND ${CMAKE_COMMAND} -E make_directory
                  ${CMAKE_CURRENT_BINARY_DIR}/docs
          COMMAND ${CMAKE_COMMAND} -E env OPX_VERSION=${PROJECT_VERSION}
                  OPX_DOCS_DIR=${CMAKE_CURRENT_BINARY_DIR}/docs
                  ${DOXYGEN_EXECUTABLE} docs/Doxyfile
          WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
          COMMENT "Generating API documentation in ${CMAKE_CURRENT_BINARY_DIR}/docs/html"
          VERBATIM
  )
else()
  message(STATUS "OmniPlexus: Doxygen not found, so the 'docs' target is "
                 "unavailable. Install Doxygen, plus Graphviz for diagrams "
                 "(Fedora: sudo dnf install doxygen graphviz; Debian/Ubuntu: "
                 "sudo apt install doxygen graphviz; macOS: brew install "
                 "doxygen graphviz; Windows: installers from doxygen.nl and "
                 "graphviz.org), then configure again.")
endif()
