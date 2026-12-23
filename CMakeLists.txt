cmake_minimum_required(VERSION 3.25)

# Must be set before project() so that it applies to every target, JUCE included.
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")

project(daw
    VERSION 0.10.0
    DESCRIPTION "Cross-platform digital audio workstation"
    LANGUAGES C CXX)

# User-visible identity, set here only: nothing else in the code depends on its values.
# The logo text is the name as the themes' logos lay it out, word by word. macOS ties
# permissions such as the microphone's to the bundle id.
set(DAW_PRODUCT_NAME "MICINSTATION")
set(DAW_LOGO_TEXT "MIC IN STATION")
set(DAW_COMPANY_NAME "tavanzz" CACHE STRING "Publisher shown in app metadata and installers")
set(DAW_BUNDLE_ID "io.github.tavanzz.micinstation")

# The app's first name, up to v0.8.0-rc.4. Never change these: copies of that app accept
# only update manifests that name its bundle id (the update id), and update themselves to
# this one, which takes over the settings and logs kept under the old name.
set(DAW_PREVIOUS_PRODUCT_NAME "DAW")
set(DAW_UPDATE_ID "io.github.tavanzz.daw")
set(DAW_REPOSITORY_URL "https://github.com/tavanzz/daw" CACHE STRING
    "GitHub repository: links in the app, and where updates come from")

# A release tag vX.Y.Z-rc.N builds version X.Y.Z (above) with the suffix "-rc.N"; the
# release workflow passes it. The full version is a semantic version.
set(DAW_VERSION_SUFFIX "" CACHE STRING "Pre-release suffix of the version, e.g. -rc.1")
if(NOT DAW_VERSION_SUFFIX MATCHES "^(-[0-9A-Za-z]+(\\.[0-9A-Za-z]+)*)?$")
    message(FATAL_ERROR "DAW_VERSION_SUFFIX must look like -rc.1, not '${DAW_VERSION_SUFFIX}'")
endif()
set(DAW_VERSION "${PROJECT_VERSION}${DAW_VERSION_SUFFIX}")

# The Ed25519 public key whose signatures the app accepts on updates (Base64, 32 bytes).
# The release workflow passes it; a build without one finds updates but cannot install
# them.
set(DAW_UPDATE_PUBLIC_KEY "" CACHE STRING "Base64 Ed25519 public key that signs updates")
if(DAW_UPDATE_PUBLIC_KEY)
    # 32 bytes in Base64: 43 characters and one "=" (CMake's regular expressions have no {n}).
    string(LENGTH "${DAW_UPDATE_PUBLIC_KEY}" key_length)
    if(NOT key_length EQUAL 44 OR NOT DAW_UPDATE_PUBLIC_KEY MATCHES "^[A-Za-z0-9+/]+=$")
        message(FATAL_ERROR "DAW_UPDATE_PUBLIC_KEY is not the Base64 of a 32-byte key")
    endif()
endif()

# Where crash reports go when the user allows it: a Sentry project's DSN (it is public by
# design: it lets a client send, not read). The release workflow passes it; without one,
# reports stay on the user's computer.
set(DAW_SENTRY_DSN "" CACHE STRING "Sentry DSN for crash reports")
if(DAW_SENTRY_DSN AND NOT DAW_SENTRY_DSN MATCHES "^https://[0-9a-f]+@[^/]+/[0-9]+$")
    message(FATAL_ERROR "DAW_SENTRY_DSN does not look like a Sentry DSN")
endif()

option(DAW_BUILD_TESTS "Build the unit tests" ON)
option(DAW_SERVER_ONLY "Build only the co-op server program (its Docker image): no audio, UI or tests" OFF)
if(DAW_SERVER_ONLY)
    set(DAW_BUILD_TESTS OFF)
endif()
option(DAW_RELEASE_SYMBOLS "Debug symbols in optimised builds (releases keep them for crash reports)" OFF)
option(DAW_ENABLE_RTSAN "Build with Clang's RealtimeSanitizer (Clang 20 or newer)" OFF)

if(DAW_ENABLE_RTSAN)
    # Applied to everything, JUCE included, before any target is created.
    # C and C++ only: assembly (sentry's libunwind on Linux) may go to another compiler.
    add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-fsanitize=realtime>)
    add_link_options(-fsanitize=realtime)
endif()

if(DAW_RELEASE_SYMBOLS)
    # Symbols for every target, JUCE's too, so crash reports can name functions; they are
    # kept apart from what ships (dSYM, PDB, a debug file) by the release workflow.
    if(MSVC)
        # In the objects (/Z7): Ninja compiles a target's files at once, and a shared
        # compile-time PDB would be written by several compilers together.
        set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT Embedded)
        add_link_options(/DEBUG /OPT:REF /OPT:ICF)
    else()
        add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-g>)
    endif()
endif()

# Same language standard for JUCE and for our code, so they agree on the ABI.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

# The C and C++ runtimes go into each program on Windows, so the installed app needs no
# Visual C++ redistributable. Set before any target exists, JUCE's and the tests' too, so
# every library agrees.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(Warnings)
include(Dependencies)
include(JuceLibrary)

if(DAW_SERVER_ONLY)
    add_subdirectory(model)
    add_subdirectory(net)
    add_subdirectory(coop)
    add_subdirectory(server)
    return()
endif()

add_subdirectory(engine)
add_subdirectory(model)
add_subdirectory(net)
add_subdirectory(coop)
add_subdirectory(server)
add_subdirectory(controller)
add_subdirectory(appearance)
add_subdirectory(services)
add_subdirectory(tools)
add_subdirectory(ui/desktop)
add_subdirectory(app)

if(DAW_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
