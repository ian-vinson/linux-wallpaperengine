# Uses an installed browser, laid out like the package "cef" of Arch Linux, instead of a downloaded one.
# Sets what the browser project's own cmake files set for the download. Nothing is copied or changed in there.

set(CEF_INCLUDE_PATH "${CEF_SYSTEM_PREFIX}/include/cef")
set(CEF_LIBRARY_DIR "${CEF_SYSTEM_PREFIX}/lib/cef")
set(CEF_LIBCEF_DLL_WRAPPER_PATH "${CEF_SYSTEM_PREFIX}/src/cef/libcef_dll")
set(CEF_LIB_DEBUG "${CEF_LIBRARY_DIR}/libcef.so")
set(CEF_LIB_RELEASE "${CEF_LIBRARY_DIR}/libcef.so")

foreach(needed "${CEF_INCLUDE_PATH}/include/cef_version.h" "${CEF_LIB_RELEASE}"
        "${CEF_LIBCEF_DLL_WRAPPER_PATH}/CMakeLists.txt")
    if(NOT EXISTS "${needed}")
        message(FATAL_ERROR "USE_SYSTEM_CEF needs the browser's files, and ${needed} is missing")
    endif()
endforeach()

set(CEF_COMPILER_DEFINES CEF_API_VERSION=${api_version})
set(CEF_COMPILER_FLAGS -fno-strict-aliasing -fstack-protector -funwind-tables -pthread)
set(CEF_CXX_COMPILER_FLAGS -fno-threadsafe-statics -std=c++20)
set(CEF_COMPILER_FLAGS_RELEASE -O2)
set(CEF_COMPILER_DEFINES_RELEASE NDEBUG)
set(CEF_EXE_LINKER_FLAGS -rdynamic)

file(STRINGS "${CEF_INCLUDE_PATH}/include/cef_version.h" version REGEX "define CEF_VERSION ")
message(STATUS "Using the installed browser in ${CEF_LIBRARY_DIR}: ${version}")

macro(SET_LIBRARY_TARGET_PROPERTIES target)
    REPLACED_SET_COMMON_TARGET_PROPERTIES(${target})
    target_include_directories(${target} PRIVATE "${CEF_LIBCEF_DLL_WRAPPER_PATH}/..")
endmacro()
