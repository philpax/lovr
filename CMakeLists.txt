cmake_minimum_required(VERSION 3.10.0)
cmake_policy(SET CMP0063 NEW)
cmake_policy(SET CMP0079 NEW)
cmake_policy(SET CMP0091 NEW)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS deployment version")
project(lovr)

# Modules
option(LOVR_ENABLE_AUDIO "Enable the audio module" ON)
option(LOVR_ENABLE_DATA "Enable the data module" ON)
option(LOVR_ENABLE_EVENT "Enable the event module" ON)
option(LOVR_ENABLE_FILESYSTEM "Enable the filesystem module" ON)
option(LOVR_ENABLE_GRAPHICS "Enable the graphics module" ON)
option(LOVR_ENABLE_HEADSET "Enable the headset module" ON)
option(LOVR_ENABLE_MATH "Enable the math module" ON)
option(LOVR_ENABLE_PHYSICS "Enable the physics module" ON)
option(LOVR_ENABLE_SYSTEM "Enable the system module" ON)
option(LOVR_ENABLE_TASK "Enable the task module" ON)
option(LOVR_ENABLE_THREAD "Enable the thread module" ON)
option(LOVR_ENABLE_TIMER "Enable the timer module" ON)

# Lua Polyfills
option(LOVR_ENABLE_UTF8 "Enable the utf8 module" ON)

# Optional Libraries
option(LOVR_USE_GLFW "Use GLFW for desktop windows" ON)
option(LOVR_USE_LUAJIT "Use LuaJIT instead of Lua" ON)
option(LOVR_USE_LUAU "Use Luau instead of Lua" OFF)
option(LOVR_EXPORT_LUA_SYMBOLS "Export the Lua C API so an external consumer can link it" OFF)
option(LOVR_LUAU_ANALYSIS "Link Luau's type checker into the library" OFF)
option(LOVR_LUAU_CODEGEN "Link Luau's native code generator into the library" OFF)
option(LOVR_USE_GLSLANG "Use glslang to compile GLSL shaders" ON)
option(LOVR_USE_VULKAN "Use the Vulkan renderer" ON)
option(LOVR_USE_WEBGPU "Use the WebGPU renderer" OFF)
option(LOVR_ENABLE_OPENVR "Build the optional Vulkan OpenVR backend" OFF)
option(LOVR_USE_STEAM_AUDIO "Use Steam Audio for audio spatialization" ON)
option(LOVR_USE_TINCTURE "Use tincture to compile shaders" OFF)

# System Libraries
option(LOVR_SYSTEM_GLFW "Use the system-provided GLFW" OFF)
option(LOVR_SYSTEM_LUA "Use the system-provided Lua" OFF)
option(LOVR_SYSTEM_OPENXR "Use the system-provided OpenXR" OFF)

# Debugging
option(LOVR_SANITIZE "Enable Address Sanitizer" OFF)
option(LOVR_PROFILE "Enable Tracy integration" OFF)
option(LOVR_BUILD_HEADSET_TESTS "Build hardware-free native headset tests" OFF)
option(LOVR_BUILD_OPENVR_COEXISTENCE "Build the opt-in OpenVR runtime coexistence driver" OFF)

# Packaging
option(LOVR_BUILD_EXE "Build an executable (or an apk on Android)" ON)
option(LOVR_BUILD_SHARED "Build a shared library (takes precedence over LOVR_BUILD_EXE)" OFF)
option(LOVR_BUILD_BUNDLE "On macOS, build a .app bundle instead of a raw program" OFF)
option(LOVR_BUILD_WITH_SYMBOLS "Build with C function symbols exposed" OFF)

set(LOVR_PROJECT "${PROJECT_SOURCE_DIR}/etc/nogame" CACHE STRING "The project folder to fuse to the build")
set(LOVR_EMBEDDED_ANALYSIS_SOURCE "" CACHE FILEPATH "Optional source using Luau analysis inside the LÖVR library")

# Setup
if(EMSCRIPTEN)
  string(CONCAT EMSCRIPTEN_LINKER_FLAGS
    "-Os "
    "-flto "
    "-sJSPI=1 "
    "-sASYNCIFY_IGNORE_INDIRECT=1 "
    "-sFORCE_FILESYSTEM=1 "
    "-sSTACK_SIZE=2MB "
    "-sINITIAL_MEMORY=1677721600 "
    "-sMIN_FIREFOX_VERSION=152 "
    "-sEXPORTED_FUNCTIONS=_main,_lovrTextureCreate,_lovrTextureDestroy,"
    "_lovrPassCreate,_lovrPassDestroy,_lovrPassSetCanvas,_lovrPassSetClear,_lovrPassSetViewMatrix,_lovrPassSetProjection,"
    "_lovrGraphicsGetBackgroundColor,_lovrGraphicsGetFormatSupport "
    "-sEXPORTED_RUNTIME_METHODS=getValue,setValue "
    "--js-library \"${PROJECT_SOURCE_DIR}/src/lib/webgpu/webgpu.js\" "
    "--js-library \"${PROJECT_SOURCE_DIR}/src/modules/headset/headset.js\" "
    "--shell-file \"${PROJECT_SOURCE_DIR}/etc/lovr.html\""
  )
  set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -sSUPPORT_LONGJMP=wasm -fno-exceptions -flto")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -sSUPPORT_LONGJMP=wasm -fno-exceptions -flto")
  set(CMAKE_C_FLAGS_RELEASE "-Oz -DNDEBUG")
  set(CMAKE_CXX_FLAGS_RELEASE "-Oz -DNDEBUG")
  if(LOVR_USE_LUAU)
    # Luau's parser and compiler throw C++ exceptions.
    string(REPLACE "-fno-exceptions" "-fwasm-exceptions" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    string(APPEND EMSCRIPTEN_LINKER_FLAGS " -fwasm-exceptions")
  endif()
  if(LOVR_ENABLE_THREAD)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -pthread")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -pthread")
  endif()
  set(CMAKE_EXECUTABLE_SUFFIX ".html")
  set(LOVR_USE_WEBGPU ON)
  set(LOVR_USE_TINCTURE ON)
  set(LOVR_USE_VULKAN OFF)
  set(LOVR_USE_STEAM_AUDIO OFF)
elseif(MSVC)
  add_compile_options(/MP)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
elseif(ANDROID)
  find_package(Java REQUIRED)
  if(LOVR_BUILD_EXE)
    set(LOVR_BUILD_SHARED ON)
  endif()
elseif(UNIX)
  find_package(PkgConfig)
  if(NOT APPLE)
    set(CMAKE_SKIP_RPATH OFF)
    set(CMAKE_EXE_LINKER_FLAGS_RELEASE "${CMAKE_EXE_LINKER_FLAGS_RELEASE} -s")
    set(CMAKE_SHARED_LINKER_FLAGS_RELEASE "${CMAKE_SHARED_LINKER_FLAGS_RELEASE} -s")
  endif()
endif()

if(NOT ANDROID AND LOVR_BUILD_SHARED)
  set(LOVR_BUILD_EXE OFF)
endif()

# GLFW
if(LOVR_USE_GLFW AND NOT (EMSCRIPTEN OR ANDROID))
  if(LOVR_SYSTEM_GLFW)
    pkg_search_module(GLFW REQUIRED glfw3)
    list(APPEND LOVR_INCLUDES ${GLFW_INCLUDE_DIRS})
    list(APPEND LOVR_LIB_DIRS ${GLFW_LIBRARY_DIRS})
    set(LOVR_GLFW ${GLFW_LIBRARIES})
  else()
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "")
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "")
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "")
    set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "")
    set(GLFW_INSTALL OFF CACHE BOOL "")
    set(GLFW_LIBRARY_TYPE "SHARED")
    add_subdirectory(deps/glfw glfw)
    set(LOVR_GLFW glfw)
  endif()
endif()

# Lua
if(LOVR_USE_LUAU)
  set(LOVR_ENABLE_UTF8 OFF)
  set(LUAU_BUILD_TESTS OFF CACHE BOOL "")
  set(LUAU_BUILD_CLI OFF CACHE BOOL "")
  set(LUAU_EXTERN_C ON CACHE BOOL "")
  set(LUAU_VECTOR_FOUR_WIDE ON CACHE BOOL "")
  add_subdirectory(deps/luau luau)
  # Luau links statically. The flat table reader and the native code generator use Luau internals, which a
  # shared library does not export.
  foreach(target Luau.VM Luau.Compiler Luau.CodeGen)
    get_target_property(defs ${target} INTERFACE_COMPILE_DEFINITIONS)
    list(FILTER defs EXCLUDE REGEX [[LUA.*_API]])
    set_target_properties(${target} PROPERTIES INTERFACE_COMPILE_DEFINITIONS "${defs}")
  endforeach()
  set(LOVR_LUA Luau.VM Luau.Compiler Luau.Ast)
  if(LOVR_EXPORT_LUA_SYMBOLS)
    # `luarequire_pushproxyrequire` lives in `Luau.Require`, and `Luau.Config`
    # is its dependency. Neither is reachable unless they are linked in.
    list(APPEND LOVR_LUA Luau.Require Luau.Config)
  else()
    set_target_properties(Luau.Config Luau.Require PROPERTIES EXCLUDE_FROM_ALL 1)
  endif()
  if(LOVR_LUAU_ANALYSIS)
    list(APPEND LOVR_LUA Luau.Analysis)
  else()
    set_target_properties(Luau.Analysis PROPERTIES EXCLUDE_FROM_ALL 1)
  endif()
  if(LOVR_LUAU_CODEGEN)
    list(APPEND LOVR_LUA Luau.CodeGen)
  else()
    set_target_properties(Luau.CodeGen PROPERTIES EXCLUDE_FROM_ALL 1)
  endif()
  set_target_properties(Luau.CLI.lib PROPERTIES EXCLUDE_FROM_ALL 1)
  set_target_properties(${LOVR_LUA} PROPERTIES POSITION_INDEPENDENT_CODE 1)
  if(WIN32)
    # Plugins import the Lua API from LÖVR, so it has to be exported.
    get_target_property(defs Luau.VM COMPILE_DEFINITIONS)
    list(FILTER defs EXCLUDE REGEX [[LUA_API]])
    set_target_properties(Luau.VM PROPERTIES COMPILE_DEFINITIONS "${defs}")
    target_compile_definitions(Luau.VM PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:LUA_API=extern\"C\" __declspec(dllexport)>")
  endif()
elseif(LOVR_USE_LUAJIT AND NOT EMSCRIPTEN)
  if(LOVR_SYSTEM_LUA)
    pkg_search_module(LUAJIT REQUIRED luajit)
    list(APPEND LOVR_LIB_DIRS ${LUAJIT_LIBRARY_DIRS})
    set(LOVR_LUA_INCLUDE ${LUAJIT_INCLUDE_DIRS})
    set(LOVR_LUA_LIB_DIR ${LUAJIT_LIBRARY_DIRS})
    set(LOVR_LUA ${LUAJIT_LIBRARIES})
  else()
    set(BUILD_SHARED_LIBS ON)
    add_subdirectory(deps/luajit luajit EXCLUDE_FROM_ALL)
    if(MSVC)
      target_compile_definitions(libluajit PRIVATE _CRT_SECURE_NO_WARNINGS)
      target_compile_definitions(minilua PRIVATE _CRT_SECURE_NO_WARNINGS)
      target_compile_definitions(buildvm PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()
    set(LOVR_LUA_INCLUDE deps/luajit/src ${CMAKE_BINARY_DIR}/luajit)
    set(LOVR_LUA libluajit)
  endif()
else()
  if(LOVR_SYSTEM_LUA)
    pkg_search_module(LUA REQUIRED lua)
    list(APPEND LOVR_LIB_DIRS ${LUA_LIBRARY_DIRS})
    set(LOVR_LUA_INCLUDE ${LUA_INCLUDE_DIRS})
    set(LOVR_LUA_LIB_DIR ${LUA_LIBRARY_DIRS})
    set(LOVR_LUA ${LUA_LIBRARIES})
  else()
    set(LUA_SRC
      lapi.c lauxlib.c lbaselib.c lcode.c ldblib.c ldebug.c ldo.c ldump.c lfunc.c lgc.c linit.c
      liolib.c llex.c lmathlib.c lmem.c loadlib.c lobject.c lopcodes.c loslib.c lparser.c lstate.c
      lstring.c lstrlib.c ltable.c ltablib.c ltm.c lundump.c lvm.c lzio.c
    )
    list(TRANSFORM LUA_SRC PREPEND deps/lua/)
    if(EMSCRIPTEN)
      add_library(lua STATIC ${LUA_SRC})
    else()
      add_library(lua SHARED ${LUA_SRC})
    endif()
    target_include_directories(lua INTERFACE deps/lua)
    if(WIN32)
      target_compile_definitions(lua PRIVATE LUA_BUILD_AS_DLL)
      target_compile_definitions(lua PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
      target_link_libraries(lua m)
      target_link_libraries(lua dl)
      target_compile_definitions(lua PRIVATE LUA_USE_DLOPEN)
    endif()
    set(LOVR_LUA lua)
  endif()
endif()

# MSDF
if(LOVR_ENABLE_DATA)
  if(NOT EMSCRIPTEN)
    set(BUILD_SHARED_LIBS ON)
  endif()
  set(MSDFGEN_CORE_ONLY ON CACHE BOOL "")
  set(MSDFGEN_BUILD_STANDALONE OFF CACHE BOOL "")
  set(MSDFGEN_USE_VCPKG OFF CACHE BOOL "")
  set(MSDFGEN_USE_CPP11 OFF CACHE BOOL "")
  add_subdirectory(deps/msdfgen msdfgen)
  set(LOVR_MSDF msdfgen-core)
  if(APPLE)
    set_target_properties(msdfgen-core PROPERTIES MACOSX_RPATH ON)
  endif()
endif()

# Jolt
if(LOVR_ENABLE_PHYSICS)
  set(BUILD_SHARED_LIBS OFF)
  set(JOLT_PHYSICS_ROOT "${PROJECT_SOURCE_DIR}/deps/jolt")
  set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "")
  set(DEBUG_RENDERER_IN_DISTRIBUTION OFF CACHE BOOL "")
  set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "")
  set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "")
  set(USE_AVX OFF CACHE BOOL "")
  set(USE_AVX2 OFF CACHE BOOL "")
  add_subdirectory(deps/joltc jolt EXCLUDE_FROM_ALL)
  set_target_properties(Jolt joltc PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
  set(LOVR_JOLT joltc)
endif()

# Steam Audio (aka phonon)
if(LOVR_USE_STEAM_AUDIO AND LOVR_ENABLE_AUDIO)
  set(BUILD_SHARED_LIBS ON)
  set(STEAMAUDIO_ENABLE_SERIALIZATION OFF CACHE BOOL "")
  set(STEAMAUDIO_ENABLE_DEFAULT_HRTF OFF CACHE BOOL "")
  set(STEAMAUDIO_ENABLE_VALIDATION OFF CACHE BOOL "")
  set(STEAMAUDIO_BUILD_TESTS OFF CACHE BOOL "")
  set(STEAMAUDIO_BUILD_BENCHMARKS OFF CACHE BOOL "")
  set(STEAMAUDIO_BUILD_SAMPLES OFF CACHE BOOL "")
  set(STEAMAUDIO_BUILD_ITESTS OFF CACHE BOOL "")
  set(STEAMAUDIO_BUILD_DOCS OFF CACHE BOOL "")
  set(STEAMAUDIO_STATIC_RUNTIME OFF CACHE BOOL "")
  set(STEAMAUDIO_ENABLE_IPP OFF CACHE BOOL "")
  set(STEAMAUDIO_ENABLE_MKL OFF CACHE BOOL "")
  set(STEAMAUDIO_ENABLE_EMBREE OFF CACHE BOOL "")
  set(STEAMAUDIO_ENABLE_FFTS OFF CACHE BOOL "")
  set(STEAMAUDIO_ENABLE_RADEONRAYS OFF CACHE BOOL "")
  set(STEAMAUDIO_ENABLE_TRUEAUDIONEXT OFF CACHE BOOL "")
  set(ZLIB_BUILD_TESTING OFF CACHE BOOL "")
  add_subdirectory(deps/phonon/core phonon)
  set(LOVR_PHONON phonon)
  set(BUILD_SHARED_LIBS OFF)
endif()

# glslang
if(LOVR_USE_GLSLANG)
  set(ENABLE_HLSL OFF CACHE BOOL "")
  set(ENABLE_OPT OFF CACHE BOOL "")
  set(BUILD_EXTERNAL OFF CACHE BOOL "")
  set(BUILD_SHARED_LIBS OFF)
  if(NOT EMSCRIPTEN)
    set(ENABLE_GLSLANG_BINARIES ON CACHE BOOL "")
  else()
    set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "")
  endif()
  add_subdirectory(deps/glslang glslang)
  target_include_directories(glslang INTERFACE deps/glslang/glslang/Include deps/glslang/glslang/Public)
  set_target_properties(glslang PROPERTIES CXX_VISIBILITY_PRESET "hidden")
  if(TARGET glslang-standalone)
    set_target_properties(glslang-standalone PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/glslang/glslang")
  endif()
  set(LOVR_GLSLANG glslang glslang-default-resource-limits)
endif()

# tincture
if(LOVR_USE_TINCTURE)
  add_subdirectory(deps/tincture tincture)
  list(APPEND LOVR_INCLUDES deps/tincture)
  set(LOVR_TINCTURE tincture)
endif()

# OpenXR
if(LOVR_ENABLE_HEADSET AND NOT EMSCRIPTEN)
  if(LOVR_SYSTEM_OPENXR AND NOT ANDROID)
    pkg_search_module(OPENXR openxr REQUIRED)
    list(APPEND LOVR_INCLUDES ${OPENXR_INCLUDE_DIRS})
    list(APPEND LOVR_LIB_DIRS ${OPENXR_LIBRARY_DIRS})
    set(LOVR_OPENXR ${OPENXR_LIBRARIES})
  else()
    if(MINGW)
      # The OpenXR SDK applies an ELF export map to shared MinGW builds.
      set(DYNAMIC_LOADER OFF CACHE BOOL "Build OpenXR as a shared library")
    else()
      set(DYNAMIC_LOADER ON CACHE BOOL "")
    endif()
    set(BUILD_WITH_WAYLAND_HEADERS OFF CACHE BOOL "")
    add_subdirectory(deps/openxr openxr EXCLUDE_FROM_ALL)
    set(LOVR_OPENXR openxr_loader)
  endif()
endif()

if(LOVR_ENABLE_OPENVR)
  if(NOT (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux") OR NOT LOVR_USE_VULKAN OR NOT LOVR_ENABLE_HEADSET)
    message(FATAL_ERROR "LOVR_ENABLE_OPENVR requires the Vulkan headset module on Linux or Windows")
  endif()
  if(WIN32)
    if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR CMAKE_C_COMPILER_ARCHITECTURE_ID MATCHES "^(ARM|arm|aarch64)")
      message(FATAL_ERROR "LOVR_ENABLE_OPENVR on Windows requires an x64 build")
    endif()
    add_library(lovr_openvr_loader SHARED IMPORTED)
    set_target_properties(lovr_openvr_loader PROPERTIES
      IMPORTED_IMPLIB "${CMAKE_CURRENT_SOURCE_DIR}/deps/openvr/lib/win64/openvr_api.lib"
      IMPORTED_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/deps/openvr/bin/win64/openvr_api.dll"
    )
    target_include_directories(lovr_openvr_loader SYSTEM INTERFACE deps/openvr/headers)
  else()
    add_library(lovr_openvr_loader STATIC
      deps/openvr/src/openvr_api_public.cpp
      deps/openvr/src/jsoncpp.cpp
      deps/openvr/src/vrcore/dirtools_public.cpp
      deps/openvr/src/vrcore/envvartools_public.cpp
      deps/openvr/src/vrcore/pathtools_public.cpp
      deps/openvr/src/vrcore/sharedlibtools_public.cpp
      deps/openvr/src/vrcore/hmderrors_public.cpp
      deps/openvr/src/vrcore/vrpathregistry_public.cpp
      deps/openvr/src/vrcore/strtools_public.cpp
    )
    target_include_directories(lovr_openvr_loader SYSTEM PUBLIC deps/openvr/headers)
    target_include_directories(lovr_openvr_loader PRIVATE deps/openvr/src deps/openvr/src/vrcore)
    target_compile_definitions(lovr_openvr_loader PRIVATE VR_API_PUBLIC VRCORE_NO_PLATFORM LINUX POSIX)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
      target_compile_definitions(lovr_openvr_loader PRIVATE LINUXARM64)
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
      target_compile_definitions(lovr_openvr_loader PRIVATE LINUX64)
    endif()
    set_target_properties(lovr_openvr_loader PROPERTIES
      CXX_STANDARD 11
      CXX_STANDARD_REQUIRED ON
      POSITION_INDEPENDENT_CODE ON
      CXX_VISIBILITY_PRESET hidden
    )
    target_link_libraries(lovr_openvr_loader PRIVATE ${CMAKE_DL_LIBS})
  endif()
  add_library(lovr_openvr_runtime STATIC src/modules/headset/openvr_runtime.c)
  target_include_directories(lovr_openvr_runtime PUBLIC src/modules)
  target_link_libraries(lovr_openvr_runtime PUBLIC lovr_openvr_loader)
  set_target_properties(lovr_openvr_runtime PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)
  if(MSVC)
    target_compile_options(lovr_openvr_runtime PRIVATE /experimental:c11atomics)
  endif()
  set(LOVR_OPENVR lovr_openvr_runtime)
endif()

# pthreads
if(LOVR_ENABLE_THREAD AND NOT (WIN32 OR EMSCRIPTEN))
  set(THREADS_PREFER_PTHREAD_FLAG ON)
  find_package(Threads REQUIRED)
  set(LOVR_PTHREADS Threads::Threads)
endif()

# LÖVR

set(LOVR_SRC
  src/core/fs.c
  src/api/api.c
  src/api/l_lovr.c
  src/modules/headset/runtime_paths.c
  src/util.c
)

if(LOVR_BUILD_EXE)
  list(APPEND LOVR_SRC src/main.c)
endif()

if(LOVR_ENABLE_GRAPHICS OR (LOVR_BUILD_HEADSET_TESTS AND CMAKE_SYSTEM_NAME STREQUAL "Linux"))
  function(compile_shaders)
    if(LOVR_USE_GLSLANG AND ENABLE_GLSLANG_BINARIES AND NOT ANDROID)
      set(GLSLANG_VALIDATOR $<TARGET_FILE:glslang-standalone>)
    elseif(Vulkan_GLSLANG_VALIDATOR_EXECUTABLE)
      set(GLSLANG_VALIDATOR "${Vulkan_GLSLANG_VALIDATOR_EXECUTABLE}")
    else()
      find_program(GLSLANG_VALIDATOR glslang)
      if(NOT GLSLANG_VALIDATOR)
        message(FATAL_ERROR "Need glslangValidator installed or LOVR_USE_GLSLANG enabled")
      endif()
    endif()
    set(LOVR_GLSL "${PROJECT_SOURCE_DIR}/etc/shaders/lovr.glsl")
    file(GLOB shader_files "etc/shaders/*.${ARGV0}")
    foreach(shader_file ${shader_files})
      string(REGEX MATCH "([^\/]+)\\.${ARGV0}$" shader ${shader_file})
      string(REPLACE ".${ARGV0}" "" shader ${shader})
      add_custom_command(
        OUTPUT ${shader_file}.h
        DEPENDS ${shader_file} ${LOVR_GLSL}
        COMMAND
          ${GLSLANG_VALIDATOR}
          --quiet
          $<$<CONFIG:Debug>:-gVS>
          --target-env vulkan1.1
          $<$<BOOL:${LOVR_USE_WEBGPU}>:-DWEBGPU>
          --vn lovr_shader_${shader}_${ARGV0}
          -o ${shader_file}.h
          ${shader_file}
      )
      list(APPEND LOVR_SHADER_HEADERS ${shader_file}.h)
    endforeach()
    set(LOVR_SHADER_HEADERS ${LOVR_SHADER_HEADERS} PARENT_SCOPE)
  endfunction()

  compile_shaders("vert")
  compile_shaders("frag")
  compile_shaders("comp")
  add_custom_target(lovr_shader_headers DEPENDS ${LOVR_SHADER_HEADERS})
endif()

# Resources
file(GLOB LOVR_RESOURCES "etc/*.ttf" "etc/*.lua" "etc/shaders/*.glsl" "src/api/l_math.lua")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${LOVR_RESOURCES})
foreach(path ${LOVR_RESOURCES})

  # Turn the absolute path into a C variable like etc_boot_lua
  file(RELATIVE_PATH identifier ${PROJECT_SOURCE_DIR} ${path})
  string(MAKE_C_IDENTIFIER ${identifier} identifier)

  # Read the file and turn the bytes into comma-separated hex literals
  file(READ ${path} data HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," data ${data})

  # Generate the output filename by adding .h to the input filename
  string(CONCAT output ${path} ".h")

  # Write some xxd-compatible C code!
  file(WRITE ${output} "const unsigned char ${identifier}[] = {${data}};\nconst unsigned int ${identifier}_len = sizeof(${identifier});\n")
  list(APPEND LOVR_RESOURCE_HEADERS ${output})
endforeach()
add_custom_target(lovr_resource_headers DEPENDS ${LOVR_RESOURCE_HEADERS})

if(LOVR_BUILD_HEADSET_TESTS)
  enable_testing()
  add_subdirectory(test/native headset-tests)
endif()

if(LOVR_BUILD_SHARED)
  add_library(lovr SHARED ${LOVR_SRC})
elseif(LOVR_BUILD_EXE)
  add_executable(lovr ${LOVR_SRC})
else()
  return()
endif()

if(LOVR_ENABLE_GRAPHICS)
  add_dependencies(lovr lovr_shader_headers)
endif()

if(NOT LOVR_BUILD_EXE)
  target_compile_definitions(lovr PUBLIC LOVR_OMIT_MAIN) # specifically for win32 WinMain
endif()

if(LOVR_BUILD_WITH_SYMBOLS)
  set_target_properties(lovr PROPERTIES C_VISIBILITY_PRESET "default")
  if(WIN32 AND LOVR_BUILD_SHARED)
    if(MSVC)
      set_target_properties(lovr PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
    else()
      target_link_options(lovr PRIVATE "LINKER:--export-all-symbols")
    endif()
  endif()
else()
  set_target_properties(lovr PROPERTIES C_VISIBILITY_PRESET "hidden")
endif()

set_target_properties(lovr PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)

target_include_directories(lovr PRIVATE
  ${LOVR_INCLUDES}
  ${LOVR_LUA_INCLUDE}
  ${PROJECT_SOURCE_DIR}/src
  ${PROJECT_SOURCE_DIR}/src/modules
  ${PROJECT_SOURCE_DIR}/etc
)

target_link_directories(lovr PRIVATE ${LOVR_LIB_DIRS})

if(LOVR_ENABLE_OPENVR)
  target_sources(lovr PRIVATE
    src/modules/headset/openvr_runtime.c
    src/modules/headset/openvr_recenter.c
    src/modules/headset/openvr_vulkan.c
    src/modules/headset/openvr_overlay.c
    src/modules/headset/openvr_projection.c
    src/modules/headset/openvr_frame.c
    src/modules/headset/openvr_events.c
    src/modules/headset/openvr_haptics.c
    src/modules/headset/openvr_foveation.c
    src/modules/headset/openvr_input.c
    src/modules/headset/openvr_assets.c
    src/modules/headset/headset_openvr.c
  )
  target_link_libraries(lovr ${CMAKE_DL_LIBS})
  target_compile_definitions(lovr PRIVATE LOVR_ENABLE_OPENVR LOVR_OPENVR_SHARED=$<BOOL:${LOVR_BUILD_SHARED}>)
  set(openvr_assets
    ${CMAKE_CURRENT_SOURCE_DIR}/etc/openvr/actions.json
    ${CMAKE_CURRENT_SOURCE_DIR}/etc/openvr/bindings_vive_controller.json
    ${CMAKE_CURRENT_SOURCE_DIR}/etc/openvr/bindings_knuckles.json
    ${CMAKE_CURRENT_SOURCE_DIR}/etc/openvr/bindings_oculus_touch.json
    ${CMAKE_CURRENT_SOURCE_DIR}/etc/openvr/bindings_frame_controller.json
    ${CMAKE_CURRENT_SOURCE_DIR}/etc/openvr/bindings_vd_hand_controller.json
  )
  set(openvr_asset_directory "$<TARGET_FILE_DIR:lovr>/lovr-openvr")
  add_custom_command(TARGET lovr POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${openvr_asset_directory}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${openvr_assets} "${openvr_asset_directory}"
    VERBATIM
  )
  set_property(TARGET lovr APPEND PROPERTY LINK_DEPENDS ${openvr_assets})
  if(WIN32)
    target_link_libraries(lovr advapi32)
    add_custom_command(TARGET lovr POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:lovr_openvr_loader> $<TARGET_FILE_DIR:lovr>
      VERBATIM
    )
  else()
    target_link_options(lovr PRIVATE "LINKER:--exclude-libs,liblovr_openvr_loader.a")
  endif()
endif()

if(LOVR_BUILD_OPENVR_COEXISTENCE)
  if(NOT LOVR_ENABLE_OPENVR OR NOT LOVR_BUILD_SHARED OR NOT LOVR_BUILD_WITH_SYMBOLS OR NOT LOVR_ENABLE_GRAPHICS OR NOT LOVR_ENABLE_HEADSET OR NOT LOVR_ENABLE_EVENT)
    message(FATAL_ERROR "OpenVR coexistence requires an OpenVR-enabled, symbol-exporting shared library with graphics, headset, and event modules")
  endif()
  target_compile_definitions(lovr PRIVATE LOVR_ENABLE_OPENVR_DIAGNOSTIC)
  add_executable(lovr_openvr_coexistence test/runtime/openvr_coexistence.c)
  target_compile_definitions(lovr_openvr_coexistence PRIVATE LOVR_ENABLE_OPENVR_DIAGNOSTIC)
  target_include_directories(lovr_openvr_coexistence PRIVATE src src/modules)
  target_link_libraries(lovr_openvr_coexistence PRIVATE lovr)
  set_target_properties(lovr_openvr_coexistence PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
  if(WIN32)
    add_dependencies(lovr_openvr_coexistence move_files)
  else()
    target_link_libraries(lovr_openvr_coexistence PRIVATE m)
    set_target_properties(lovr_openvr_coexistence PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/runtime-tests")
  endif()
endif()

target_link_libraries(lovr
  ${LOVR_GLFW}
  ${LOVR_LUA}
  ${LOVR_MSDF}
  ${LOVR_JOLT}
  ${LOVR_PHONON}
  ${LOVR_GLSLANG}
  ${LOVR_TINCTURE}
  ${LOVR_OPENXR}
  ${LOVR_OPENVR}
  ${LOVR_PTHREADS}
  ${EMSCRIPTEN_LINKER_FLAGS}
)

if(LOVR_USE_LUAU AND LOVR_EXPORT_LUA_SYMBOLS)
  # A consumer that links the Lua C API out of this library needs the symbols
  # to be present in it. Nothing in LOVR references these, so `--as-needed`
  # drops the archive members that define them and the exports go with them;
  # `--undefined=` forces each member in, and the default visibility
  # (`ENABLE_EXPORTS`) exports it.
  foreach(symbol lua_error lua_getmetatablepointer lua_gcdump luarequire_pushproxyrequire lua_vm_is_topframe)
    if(MSVC)
      target_link_options(lovr PRIVATE "/INCLUDE:${symbol}")
    else()
      target_link_options(lovr PRIVATE "LINKER:--undefined=${symbol}")
    endif()
  endforeach()
endif()

set(LOVR_LUAU_WHOLE_ARCHIVES)
if(LOVR_USE_LUAU AND LOVR_LUAU_CODEGEN AND LOVR_EXPORT_LUA_SYMBOLS)
  # Keep the complete CodeGen C API available to external Lua consumers.
  list(APPEND LOVR_LUAU_WHOLE_ARCHIVES "$<TARGET_FILE:Luau.CodeGen>")
endif()

if(LOVR_USE_LUAU AND LOVR_LUAU_ANALYSIS)
  # Nothing in LOVR references the type checker, so a plain archive reference
  # pulls in none of it and the library exports nothing. `--undefined=` takes
  # one symbol at a time, which does not suit a C++ surface, so the archive
  # goes in whole.
  #
  # It belongs in the library rather than in a consumer's own binary: two
  # copies of Luau unify their FFlag statics as GNU unique symbols, which makes
  # a flag register onto `FValue<bool>::list` twice and its `next` point at
  # itself, and static initialisation then spins on the first traversal.
  list(APPEND LOVR_LUAU_WHOLE_ARCHIVES "$<TARGET_FILE:Luau.Analysis>")
endif()

if(LOVR_LUAU_WHOLE_ARCHIVES)
  if(MSVC)
    foreach(archive IN LISTS LOVR_LUAU_WHOLE_ARCHIVES)
      target_link_options(lovr PRIVATE "/WHOLEARCHIVE:${archive}")
    endforeach()
  else()
    # One group keeps CMake option de-duplication from stripping repeated archive delimiters.
    target_link_options(lovr PRIVATE "-Wl,--whole-archive" ${LOVR_LUAU_WHOLE_ARCHIVES} "-Wl,--no-whole-archive")
  endif()
endif()

if(LOVR_EMBEDDED_ANALYSIS_SOURCE)
  if(NOT LOVR_USE_LUAU OR NOT LOVR_LUAU_ANALYSIS)
    message(FATAL_ERROR "Embedding an analysis source requires Luau analysis")
  endif()
  target_sources(lovr PRIVATE "${LOVR_EMBEDDED_ANALYSIS_SOURCE}")
endif()

if(LOVR_SANITIZE)
  if(MSVC)
    target_compile_options(lovr PRIVATE "/fsanitize=address")
    target_link_options(lovr PRIVATE "/INCREMENTAL:NO")
  else()
    set(LOVR_SANITIZE_FLAGS "-fsanitize=address,undefined" "-O1" "-fno-omit-frame-pointer")
    target_compile_options(lovr PRIVATE ${LOVR_SANITIZE_FLAGS})
    target_link_options(lovr PRIVATE ${LOVR_SANITIZE_FLAGS})
  endif()
endif()

if(LOVR_PROFILE)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    message(FATAL_ERROR "You probably want to build in release mode when Tracy is enabled")
  endif()
  option(TRACY_ENABLE "" ON)
  add_subdirectory(deps/tracy)
  target_compile_definitions(lovr PRIVATE LOVR_PROFILE)
  target_link_libraries(lovr Tracy::TracyClient)
  target_include_directories(lovr PRIVATE deps/tracy/public/tracy)
endif()

if(LOVR_USE_LUAU)
  target_compile_definitions(lovr PRIVATE LOVR_USE_LUAU)
  target_sources(lovr PRIVATE src/api/luautable.cpp)
  target_include_directories(lovr PRIVATE deps/luau/VM/src)
  if(LOVR_LUAU_CODEGEN)
    target_compile_definitions(lovr PRIVATE LOVR_LUAU_CODEGEN)
    target_sources(lovr PRIVATE src/api/codegen.cpp)
    target_include_directories(lovr PRIVATE deps/luau/VM/src)
  endif()
endif()

if(LOVR_ENABLE_AUDIO)
  target_sources(lovr PRIVATE
    src/modules/audio/audio.c
    src/api/l_audio.c
    src/api/l_audio_source.c
    src/api/l_audio_audioMesh.c
    src/lib/miniaudio/miniaudio.c
  )

  if(LOVR_USE_STEAM_AUDIO)
    target_include_directories(lovr PRIVATE deps/phonon/core/src/core)
    target_include_directories(lovr PRIVATE "${PROJECT_BINARY_DIR}/phonon/src/core")
    target_compile_definitions(lovr PRIVATE LOVR_USE_PHONON)
  endif()
else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_AUDIO)
endif()

if(LOVR_ENABLE_DATA)
  target_sources(lovr PRIVATE
    src/modules/data/data.c
    src/modules/data/blob.c
    src/modules/data/image.c
    src/modules/data/modelData.c
    src/modules/data/modelData_gltf.c
    src/modules/data/modelData_obj.c
    src/modules/data/modelData_stl.c
    src/modules/data/rasterizer.c
    src/modules/data/sound.c
    src/api/l_data.c
    src/api/l_data_audioStream.c
    src/api/l_data_blob.c
    src/api/l_data_image.c
    src/api/l_data_modelData.c
    src/api/l_data_rasterizer.c
    src/api/l_data_sound.c
    src/lib/minimp3/minimp3.c
    src/lib/sdefl/sdefl.c
    src/lib/stb/stb_image.c
    src/lib/stb/stb_truetype.c
    src/lib/stb/stb_vorbis.c
    src/lib/jsmn/jsmn.c
  )
else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_DATA)
endif()

if(LOVR_ENABLE_EVENT)
  target_sources(lovr PRIVATE
    src/modules/event/event.c
    src/api/l_event.c
  )
else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_EVENT)
endif()

if(LOVR_ENABLE_FILESYSTEM)
  target_sources(lovr PRIVATE
    src/modules/filesystem/filesystem.c
    src/api/l_filesystem.c
    src/api/l_filesystem_file.c
    src/lib/miniz/miniz_tinfl.c
  )

  # dmon
  if(NOT EMSCRIPTEN)
    target_sources(lovr PRIVATE src/lib/dmon/dmon.c)
    if(APPLE)
      find_library(CORE_FOUNDATION CoreFoundation)
      find_library(CORE_SERVICES CoreServices)
      target_link_libraries(lovr "${CORE_FOUNDATION}" "${CORE_SERVICES}")
    endif()
  endif()
else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_FILESYSTEM)
endif()

if(LOVR_ENABLE_GRAPHICS)
  target_sources(lovr PRIVATE
    src/core/spv.c
    src/modules/graphics/graphics.c
    src/api/l_graphics.c
    src/api/l_graphics_buffer.c
    src/api/l_graphics_texture.c
    src/api/l_graphics_sampler.c
    src/api/l_graphics_shader.c
    src/api/l_graphics_material.c
    src/api/l_graphics_font.c
    src/api/l_graphics_mesh.c
    src/api/l_graphics_model.c
    src/api/l_graphics_raytracer.c
    src/api/l_graphics_readback.c
    src/api/l_graphics_pass.c
  )

  if(LOVR_USE_GLSLANG)
    target_compile_definitions(lovr PRIVATE LOVR_USE_GLSLANG)
  endif()

  if(LOVR_USE_VULKAN)
    target_compile_definitions(lovr PRIVATE LOVR_VK)
    target_include_directories(lovr PRIVATE deps/vulkan-headers/include)
    target_sources(lovr PRIVATE src/core/gpu_vk.c)
  endif()

  if(LOVR_USE_WEBGPU)
    target_compile_definitions(lovr PRIVATE LOVR_WEBGPU)
    target_sources(lovr PRIVATE src/core/gpu_web.c)
  endif()

else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_GRAPHICS)
endif()


if(LOVR_ENABLE_HEADSET)
  target_sources(lovr PRIVATE
    src/api/l_headset.c
    src/api/l_headset_layer.c
  )

  if(NOT EMSCRIPTEN)
    target_sources(lovr PRIVATE src/modules/headset/headset.c src/modules/headset/headset_openxr.c)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
      target_sources(lovr PRIVATE src/modules/headset/monado_recenter.c)
      target_include_directories(lovr PRIVATE deps/monado)
    endif()
    if(LOVR_SYSTEM_OPENXR)
      target_compile_definitions(lovr PRIVATE LOVR_SYSTEM_OPENXR)
    endif()
  endif()
else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_HEADSET)
endif()

if(LOVR_ENABLE_MATH)
  target_sources(lovr PRIVATE
    src/modules/math/math.c
    src/api/l_math.c
    src/api/l_math_curve.c
    src/api/l_math_mat4.c
    src/api/l_math_randomGenerator.c
    src/lib/noise/simplexnoise1234.c
  )
else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_MATH)
endif()

if(LOVR_ENABLE_PHYSICS)
  target_sources(lovr PRIVATE
    src/modules/physics/physics.c
    src/api/l_physics.c
    src/api/l_physics_collider.c
    src/api/l_physics_contact.c
    src/api/l_physics_joints.c
    src/api/l_physics_shapes.c
    src/api/l_physics_world.c
  )
else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_PHYSICS)
endif()

if(LOVR_ENABLE_SYSTEM)
  target_sources(lovr PRIVATE
    src/modules/system/system.c
    src/api/l_system.c
  )

  if(LOVR_USE_GLFW)
    target_compile_definitions(lovr PRIVATE LOVR_USE_GLFW)
  endif()
else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_SYSTEM)
endif()

if(LOVR_ENABLE_TASK)
  target_sources(lovr PRIVATE
    src/modules/task/task.c
    src/api/l_task.c
  )
else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_TASK)
endif()

if(LOVR_ENABLE_THREAD)
  target_sources(lovr PRIVATE
    src/core/job.c
    src/modules/thread/thread.c
    src/api/l_thread.c
    src/api/l_thread_channel.c
    src/api/l_thread_thread.c
  )
else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_THREAD)
endif()

if(LOVR_ENABLE_TIMER)
  target_sources(lovr PRIVATE src/modules/timer/timer.c src/api/l_timer.c)
else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_TIMER)
endif()

if(LOVR_ENABLE_UTF8)
  target_sources(lovr PRIVATE src/lib/luax/lutf8lib.c)
else()
  target_compile_definitions(lovr PRIVATE LOVR_DISABLE_UTF8)
endif()

# Plugins
if(WIN32 AND LOVR_USE_LUAU AND LOVR_BUILD_EXE)
  set_target_properties(lovr PROPERTIES ENABLE_EXPORTS ON)
endif()

if(NOT EMSCRIPTEN)
  set(LOVR 1)
  if(NOT DEFINED LOVR_PLUGINS)
    file(GLOB LOVR_PLUGINS ${CMAKE_SOURCE_DIR}/plugins/*)
  endif()
  function(glob_targets dir targets)
    get_directory_property(subdirectories DIRECTORY "${dir}" SUBDIRECTORIES)
    foreach(subdirectory IN LISTS subdirectories)
      glob_targets("${subdirectory}" ${targets})
    endforeach()
    get_directory_property(dir_targets DIRECTORY "${dir}" BUILDSYSTEM_TARGETS)
    set(${targets} ${${targets}} ${dir_targets} PARENT_SCOPE)
  endfunction()
  foreach(PLUGIN_PATH ${LOVR_PLUGINS})
    if(IS_DIRECTORY ${PLUGIN_PATH} AND EXISTS ${PLUGIN_PATH}/CMakeLists.txt AND NOT ${PLUGIN_PATH} MATCHES "[/\\]\\.")
      get_filename_component(PLUGIN "${PLUGIN_PATH}" NAME)
      add_subdirectory(${PLUGIN_PATH} "${PROJECT_BINARY_DIR}/plugins/${PLUGIN}" EXCLUDE_FROM_ALL)
      get_directory_property(PLUGIN_TARGETS DIRECTORY ${PLUGIN_PATH} DEFINITION LOVR_PLUGIN_TARGETS)
      if(NOT PLUGIN_TARGETS)
        glob_targets(${PLUGIN_PATH} PLUGIN_TARGETS)
      endif()
      set_target_properties(${PLUGIN_TARGETS} PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/plugins/${PLUGIN}")
      foreach(PLUGIN_TARGET ${PLUGIN_TARGETS})
        target_include_directories(${PLUGIN_TARGET} BEFORE PRIVATE ${LOVR_LUA_INCLUDE})
        target_link_directories(${PLUGIN_TARGET} PRIVATE ${LOVR_LUA_LIB_DIR})
        if(LOVR_USE_LUAU)
          # A plugin takes Luau from LÖVR instead of linking its own copy.  A second copy in the process hangs while it
          # loads, and tables it creates point at an empty node that the first copy's collector would free.
          target_include_directories(${PLUGIN_TARGET} PRIVATE $<TARGET_PROPERTY:Luau.VM,INTERFACE_INCLUDE_DIRECTORIES>)
          target_compile_definitions(${PLUGIN_TARGET} PRIVATE $<TARGET_PROPERTY:Luau.VM,INTERFACE_COMPILE_DEFINITIONS>)
          get_target_property(PLUGIN_TYPE ${PLUGIN_TARGET} TYPE)
          if(NOT PLUGIN_TYPE STREQUAL "STATIC_LIBRARY")
            if(WIN32 OR ANDROID)
              target_link_libraries(${PLUGIN_TARGET} lovr)
            elseif(APPLE)
              target_link_options(${PLUGIN_TARGET} PRIVATE "LINKER:-undefined,dynamic_lookup")
            endif()
          endif()
        else()
          target_link_libraries(${PLUGIN_TARGET} ${LOVR_LUA})
        endif()
      endforeach()
      list(APPEND ALL_PLUGIN_TARGETS ${PLUGIN_TARGETS})
    endif()
  endforeach()
endif()

if(NOT ANDROID)
  add_custom_command(TARGET lovr POST_BUILD
    WORKING_DIRECTORY "${LOVR_PROJECT}"
    COMMAND ${CMAKE_COMMAND} -E tar c "${PROJECT_BINARY_DIR}/project.lovr" --format=zip .
  )
  if(APPLE AND LOVR_BUILD_BUNDLE)
    add_custom_command(TARGET lovr POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy project.lovr lovr.app/Contents/Resources)
  elseif(NOT EMSCRIPTEN)
    add_custom_command(TARGET lovr POST_BUILD COMMAND ${CMAKE_COMMAND} -E cat project.lovr >> "$<TARGET_FILE:lovr>")
  endif()
endif()

if(LOVR_VERSION_HASH)
  target_compile_definitions(lovr PRIVATE LOVR_VERSION_HASH=${LOVR_VERSION_HASH})
endif()

# Add a custom target that is always out of date so libraries are always moved
add_custom_target(move_files ALL)

# Moves something from etc to the build directory
function(move_resource)
  set(SRC "${PROJECT_SOURCE_DIR}/etc/${ARGV0}")
  add_custom_command(TARGET lovr POST_BUILD
    DEPENDS ${SRC}
    COMMAND ${CMAKE_COMMAND} -E copy ${SRC} $<TARGET_FILE_DIR:lovr>/${ARGV0}
  )
endfunction()

# Warnings
if(NOT MSVC)
  target_compile_options(lovr PRIVATE -Werror -Wreturn-type)
endif()

# Platforms
if(WIN32)
  target_sources(lovr PRIVATE src/core/os_win32.c etc/lovr.rc)
  target_link_libraries(lovr dwmapi)
  if(MSVC)
    target_compile_options(lovr PRIVATE /wd4244 /experimental:c11atomics)
    # Excuse anonymous union for type punning
    set_source_files_properties(src/util.c src/modules/graphics/graphics.c PROPERTIES COMPILE_FLAGS /wd4116)
    # Excuse unsigned negation for flag-magic bit math
    set_source_files_properties(src/modules/audio/audio.c PROPERTIES COMPILE_FLAGS /wd4146)
    set_source_files_properties(src/lib/minimp3/minimp3.c PROPERTIES COMPILE_FLAGS /wd4267)
    if(NOT LOVR_BUILD_SHARED)
      set_target_properties(lovr PROPERTIES LINK_FLAGS_DEBUG "/SUBSYSTEM:console /ENTRY:WinMainCRTStartup")
      set_target_properties(lovr PROPERTIES LINK_FLAGS_RELEASE "/SUBSYSTEM:windows /ENTRY:WinMainCRTStartup")
    endif()
  else()
    set_target_properties(lovr PROPERTIES COMPILE_FLAGS "-MP")
  endif()
  if(MINGW)
    target_compile_definitions(lovr PRIVATE __STDC_NO_THREADS__=1)
    target_include_directories(lovr PRIVATE ${PROJECT_SOURCE_DIR}/src/lib/std)
    target_link_libraries(lovr pthread)
  endif()
  target_compile_definitions(lovr PRIVATE _CRT_SECURE_NO_WARNINGS)
  target_compile_definitions(lovr PRIVATE _CRT_NONSTDC_NO_WARNINGS)

  function(move_dll)
    if(TARGET ${ARGV0})
      add_custom_command(TARGET move_files POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy
        $<TARGET_FILE:${ARGV0}>
        $<TARGET_FILE_DIR:lovr>/$<TARGET_FILE_NAME:${ARGV0}>
      )
    endif()
  endfunction()

  move_dll(${LOVR_GLFW})
  move_dll(${LOVR_LUA})
  move_dll(${LOVR_MSDF})
  move_dll(${LOVR_JOLT})
  move_dll(${LOVR_GLSLANG})
  move_dll(${LOVR_OPENXR})
  move_dll(${LOVR_PHONON})
  foreach(target ${ALL_PLUGIN_TARGETS})
    move_dll(${target})
  endforeach()
  move_resource("lovrc.bat")
elseif(APPLE)
  find_library(AVFOUNDATION AVFoundation)
  target_link_libraries(lovr objc ${AVFOUNDATION})
  target_include_directories(lovr PRIVATE ${PROJECT_SOURCE_DIR}/src/lib/std)
  target_sources(lovr PRIVATE src/core/os_macos.c)
  set_source_files_properties(src/core/os_macos.c PROPERTIES COMPILE_FLAGS -xobjective-c)
  set_target_properties(lovr PROPERTIES
    MACOSX_RPATH TRUE
    BUILD_WITH_INSTALL_RPATH TRUE
    INSTALL_RPATH "@executable_path"
    ENABLE_EXPORTS ON
  )
  if(LOVR_BUILD_BUNDLE)
    set(EXE_DIR ${PROJECT_BINARY_DIR}/lovr.app/Contents/MacOS)
    target_sources(lovr PRIVATE "${PROJECT_SOURCE_DIR}/etc/lovr.icns")
    set_target_properties(lovr PROPERTIES
      MACOSX_BUNDLE TRUE
      MACOSX_BUNDLE_INFO_PLIST "${PROJECT_SOURCE_DIR}/etc/Info.plist"
      RESOURCE "${PROJECT_SOURCE_DIR}/etc/lovr.icns"
    )
  else()
    set(EXE_DIR ${PROJECT_BINARY_DIR}/bin)
    set_target_properties(lovr PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
  endif()
  function(move_lib)
    if(TARGET ${ARGV0})
      get_target_property(TARGET_TYPE ${ARGV0} TYPE)
      if(${TARGET_TYPE} STREQUAL "SHARED_LIBRARY")
        add_custom_command(TARGET move_files POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E copy
          $<TARGET_SONAME_FILE:${ARGV0}>
          ${EXE_DIR}/$<TARGET_SONAME_FILE_NAME:${ARGV0}>
        )
      else()
        add_custom_command(TARGET move_files POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E copy
          $<TARGET_FILE:${ARGV0}>
          ${EXE_DIR}/$<TARGET_FILE_NAME:${ARGV0}>
        )
      endif()
    endif()
  endfunction()
  move_lib(${LOVR_GLFW})
  move_lib(${LOVR_LUA})
  move_lib(${LOVR_MSDF})
  move_lib(${LOVR_JOLT})
  move_lib(${LOVR_GLSLANG})
  move_lib(${LOVR_OPENXR})
  move_lib(${LOVR_PHONON})
  foreach(target ${ALL_PLUGIN_TARGETS})
    move_lib(${target})
  endforeach()
elseif(EMSCRIPTEN)
  target_sources(lovr PRIVATE src/core/os_wasm.c)
  set_target_properties(lovr PROPERTIES ENABLE_EXPORTS ON)
  configure_file(etc/lovr.ico favicon.ico COPYONLY)
elseif(ANDROID)
  set(ANDROID_MANIFEST "${PROJECT_SOURCE_DIR}/etc/AndroidManifest.xml" CACHE STRING "The AndroidManifest.xml file to use")
  file(READ ${ANDROID_MANIFEST} ANDROID_MANIFEST_CONTENT)
  string(REGEX MATCH "package=\"([^\"]*)" _ ${ANDROID_MANIFEST_CONTENT})
  set(ANDROID_PACKAGE ${CMAKE_MATCH_1})

  string(REPLACE "." "_" ANDROID_PACKAGE_C ${ANDROID_PACKAGE})
  string(REPLACE "." "/" ANDROID_PACKAGE_JAVA ${ANDROID_PACKAGE})
  configure_file(${PROJECT_SOURCE_DIR}/etc/Activity.java ${PROJECT_BINARY_DIR}/Activity.java)
  configure_file(${PROJECT_SOURCE_DIR}/etc/ic_launcher.xml ${PROJECT_BINARY_DIR}/res/drawable/ic_launcher.xml)
  target_compile_definitions(lovr PRIVATE "LOVR_JAVA_PACKAGE=${ANDROID_PACKAGE_C}")

  set(ANDROID_MIN_SDK_VERSION ${ANDROID_NATIVE_API_LEVEL})
  set(ANDROID_TARGET_SDK_VERSION ${ANDROID_MIN_SDK_VERSION} CACHE STRING "The targetSdkVersion to use")

  target_sources(lovr PRIVATE src/core/os_android.c)
  target_link_libraries(lovr log android dl)
  target_include_directories(lovr PRIVATE "${ANDROID_NDK}/sources/android/native_app_glue")

  # Dynamically linked targets output libraries in raw/lib/<ABI> for easy including in apk with aapt
  set_target_properties(
    lovr
    ${LOVR_JOLT}
    ${LOVR_MSDF}
    ${LOVR_LUA}
    ${LOVR_GLSLANG}
    ${LOVR_PHONON}
    PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/raw/lib/${ANDROID_ABI}"
  )

  # Build Lua libraries with global symbols, so plugins don't need to explicitly link against Lua
  foreach(target ${LOVR_LUA})
    target_link_options(${target} PRIVATE "-Wl,-z,global")
  endforeach()

  if(LOVR_BUILD_EXE)
    set(ANDROID_JAR "${ANDROID_SDK}/platforms/${ANDROID_PLATFORM}/android.jar")
    set(ANDROID_TOOLS "${ANDROID_SDK}/build-tools/${ANDROID_BUILD_TOOLS_VERSION}")

    add_custom_command(TARGET move_files POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy
      $<TARGET_SONAME_FILE:${LOVR_OPENXR}>
      raw/lib/${ANDROID_ABI}/libopenxr_loader.so
    )

    configure_file("${ANDROID_NDK}/toolchains/llvm/prebuilt/${ANDROID_HOST_TAG}/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "raw/lib/${ANDROID_ABI}/libc++_shared.so" COPYONLY)

    # Make an apk
    add_custom_target(
      buildAPK ALL
      WORKING_DIRECTORY ${PROJECT_BINARY_DIR}
      COMMAND ${CMAKE_COMMAND} -E copy "${ANDROID_MANIFEST}" AndroidManifest.xml
      COMMAND ${Java_JAVAC_EXECUTABLE} -classpath "${ANDROID_JAR}" -d . Activity.java
      COMMAND ${ANDROID_TOOLS}/d8 --min-api ${ANDROID_NATIVE_API_LEVEL} --output raw ${ANDROID_PACKAGE_JAVA}/Activity.class
      COMMAND
        ${ANDROID_TOOLS}/aapt
        package -f
        -0 so
        -M AndroidManifest.xml
        -S res
        --min-sdk-version ${ANDROID_MIN_SDK_VERSION}
        --target-sdk-version ${ANDROID_TARGET_SDK_VERSION}
        -I ${ANDROID_JAR}
        -F lovr.unaligned.apk
        -A "${LOVR_PROJECT}"
        raw
      COMMAND ${ANDROID_TOOLS}/zipalign -f -p 4 lovr.unaligned.apk lovr.unsigned.apk
      COMMAND ${ANDROID_TOOLS}/apksigner
        sign
        --ks ${ANDROID_KEYSTORE}
        $<$<BOOL:${ANDROID_KEYSTORE_PASS}>:--ks-pass> $<$<BOOL:${ANDROID_KEYSTORE_PASS}>:${ANDROID_KEYSTORE_PASS}>
        $<$<BOOL:${ANDROID_KEY_PASS}>:--key-pass> $<$<BOOL:${ANDROID_KEY_PASS}>:${ANDROID_KEY_PASS}>
        --in lovr.unsigned.apk
        --out lovr.apk
      COMMAND ${CMAKE_COMMAND} -E remove lovr.unaligned.apk lovr.unsigned.apk AndroidManifest.xml Activity.java
      COMMAND ${CMAKE_COMMAND} -E remove_directory org
    )

    add_dependencies(buildAPK lovr)

    if(CMAKE_BUILD_TYPE STREQUAL Release)
      add_custom_target(
        strip ALL
        WORKING_DIRECTORY ${PROJECT_BINARY_DIR}
        COMMAND ${CMAKE_STRIP} raw/lib/${ANDROID_ABI}/*.so
      )
      add_dependencies(strip lovr)
      add_dependencies(buildAPK strip)
    endif()

    # Copy plugin libraries to lib folder before packaging APK
    foreach(target ${ALL_PLUGIN_TARGETS})
      get_target_property(TARGET_TYPE ${target} TYPE)
      if(${TARGET_TYPE} STREQUAL "SHARED_LIBRARY")
        add_custom_command(TARGET move_files POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E copy
            $<TARGET_FILE:${target}>
            raw/lib/${ANDROID_ABI}/$<TARGET_SONAME_FILE_NAME:${target}>
        )
      elseif(${TARGET_TYPE} STREQUAL "MODULE_LIBRARY")
        add_custom_command(TARGET move_files POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E copy
            $<TARGET_FILE:${target}>
            raw/lib/${ANDROID_ABI}/$<TARGET_FILE_NAME:${target}>
        )
      endif()
    endforeach()
    add_dependencies(buildAPK move_files)
  endif()
elseif(UNIX)
  target_sources(lovr PRIVATE src/core/os_linux.c)
  if(LOVR_USE_GLFW)
    target_link_libraries(lovr X11 xcb X11-xcb)
  else()
    target_link_libraries(lovr xcb xcb-xinput xcb-xkb xkbcommon xkbcommon-x11)
  endif()
  set_target_properties(lovr PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    BUILD_WITH_INSTALL_RPATH TRUE
    INSTALL_RPATH "\$ORIGIN"
    ENABLE_EXPORTS ON
  )
  function(move_lib)
    if(TARGET ${ARGV0})
      get_target_property(TARGET_TYPE ${ARGV0} TYPE)
      if(${TARGET_TYPE} STREQUAL "MODULE_LIBRARY")
        add_custom_command(TARGET move_files POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E copy
          $<TARGET_FILE:${ARGV0}>
          ${CMAKE_BINARY_DIR}/bin/$<TARGET_FILE_NAME:${ARGV0}>
        )
      elseif(${TARGET_TYPE} STREQUAL "SHARED_LIBRARY")
        add_custom_command(TARGET move_files POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E copy
          $<TARGET_SONAME_FILE:${ARGV0}>
          ${CMAKE_BINARY_DIR}/bin/$<TARGET_SONAME_FILE_NAME:${ARGV0}>
        )
      endif()
    endif()
  endfunction()
  move_lib(${LOVR_GLFW})
  move_lib(${LOVR_LUA})
  move_lib(${LOVR_MSDF})
  move_lib(${LOVR_JOLT})
  move_lib(${LOVR_GLSLANG})
  move_lib(${LOVR_OPENXR})
  move_lib(${LOVR_PHONON})
  foreach(target ${ALL_PLUGIN_TARGETS})
    move_lib(${target})
  endforeach()
  if(LOVR_BUILD_BUNDLE)
    move_resource("lovr.desktop")
    move_resource("AppRun")
    move_resource("lovr.png")
  endif()
endif()
