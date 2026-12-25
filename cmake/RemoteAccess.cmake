# What playing from a phone through this Mudlet needs (src/TRemoteAccess.h): libdatachannel for the WebRTC data
# channel and the introducing server's WebSocket, and Nayuki's QR code generator for the pairing code. Each comes from
# the system where CMake finds it, and is otherwise fetched at configure time, pinned.

include(FetchContent)

# EVP_EC_gen(), which makes this PC's key, is OpenSSL 3's
find_package(OpenSSL 3.0)
if(NOT OpenSSL_FOUND)
  message(FATAL_ERROR "Playing from a phone needs OpenSSL 3 or later, which was not found: install its development files, or build without it with -DUSE_REMOTE_ACCESS=OFF")
endif()

# 0.25 takes the introducing server's certificate authorities as PEM text, not only as a file
find_package(LibDataChannel 0.25 CONFIG QUIET)
if(TARGET LibDataChannel::LibDataChannel)
  set(MUDLET_LIBDATACHANNEL LibDataChannel::LibDataChannel)
  message(STATUS "Remote access: using the libdatachannel found at ${LibDataChannel_DIR}")
else()
  # Normal variables in a block, so its options reach neither the cache nor the rest of Mudlet: its
  # option(BUILD_SHARED_LIBS ON) would otherwise make every library declared after it a shared one
  block(SCOPE_FOR VARIABLES)
    set(BUILD_SHARED_LIBS OFF)
    # Data channels only: no media, so no libsrtp
    set(NO_MEDIA ON)
    set(NO_EXAMPLES ON)
    set(NO_TESTS ON)
    # Out of all, which also keeps its install() rules out of Mudlet's packages; FetchContent takes
    # EXCLUDE_FROM_ALL only from CMake 3.28, so before that it is added here
    if(CMAKE_VERSION VERSION_LESS 3.28)
      set(excluded)
    else()
      set(excluded EXCLUDE_FROM_ALL)
    endif()
    FetchContent_Declare(libdatachannel
                         GIT_REPOSITORY https://github.com/paullouisageneau/libdatachannel.git
                         GIT_TAG af4d275e6a61ba3da7ed83dec8d2edb63f51a2bc # v0.25.0
                         GIT_SUBMODULES deps/plog deps/usrsctp deps/libjuice
                         ${excluded})
    if(CMAKE_VERSION VERSION_LESS 3.28)
      FetchContent_GetProperties(libdatachannel)
      if(NOT libdatachannel_POPULATED)
        FetchContent_Populate(libdatachannel)
        add_subdirectory(${libdatachannel_SOURCE_DIR} ${libdatachannel_BINARY_DIR} EXCLUDE_FROM_ALL)
      endif()
    else()
      FetchContent_MakeAvailable(libdatachannel)
    endif()
    # libdatachannel defines NOMINMAX for every Windows build, while its usrsctp takes min() and max() from
    # windows.h under MinGW and so fails to compile without them
    if(MINGW)
      set(usrsctp_dir ${libdatachannel_SOURCE_DIR}/deps/usrsctp/usrsctplib)
      get_property(usrsctp_definitions DIRECTORY ${usrsctp_dir} PROPERTY COMPILE_DEFINITIONS)
      list(REMOVE_ITEM usrsctp_definitions NOMINMAX)
      set_property(DIRECTORY ${usrsctp_dir} PROPERTY COMPILE_DEFINITIONS "${usrsctp_definitions}")
    endif()
  endblock()
  set(MUDLET_LIBDATACHANNEL LibDataChannel::LibDataChannelStatic)
  message(STATUS "Remote access: building libdatachannel from source")
endif()

# A distribution's (Debian's libqrcodegencpp-dev) where there is one
find_path(QRCODEGEN_INCLUDE_DIR qrcodegen.hpp PATH_SUFFIXES qrcodegencpp qrcodegen)
find_library(QRCODEGEN_LIBRARY NAMES qrcodegencpp)
if(QRCODEGEN_INCLUDE_DIR AND QRCODEGEN_LIBRARY)
  add_library(mudlet_qrcodegen INTERFACE)
  target_include_directories(mudlet_qrcodegen SYSTEM INTERFACE ${QRCODEGEN_INCLUDE_DIR})
  target_link_libraries(mudlet_qrcodegen INTERFACE ${QRCODEGEN_LIBRARY})
  message(STATUS "Remote access: using the QR code generator found at ${QRCODEGEN_LIBRARY}")
else()
  # Nothing is at this subdirectory, so FetchContent_MakeAvailable only fetches it, and its source is built here
  FetchContent_Declare(qrcodegen
                       GIT_REPOSITORY https://github.com/nayuki/QR-Code-generator.git
                       GIT_TAG 720f62bddb7226106071d4728c292cb1df519ceb # v1.8.0
                       SOURCE_SUBDIR mudlet-builds-this-itself)
  FetchContent_MakeAvailable(qrcodegen)
  add_library(mudlet_qrcodegen STATIC ${qrcodegen_SOURCE_DIR}/cpp/qrcodegen.cpp)
  target_include_directories(mudlet_qrcodegen SYSTEM PUBLIC ${qrcodegen_SOURCE_DIR}/cpp)
  set_target_properties(mudlet_qrcodegen PROPERTIES POSITION_INDEPENDENT_CODE ON AUTOMOC OFF)
endif()
