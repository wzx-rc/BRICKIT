# ArchViz for iPad: the building editor of src/archviz (the very sources of ArchViz.exe) on the Lit renderer of the
# WZX engine (Diligent Engine, Vulkan translated to Metal by MoltenVK), as BrickIt iPad. HQ only: no ray tracing.
# Built on a GitHub macOS runner (.github/workflows/archviz-ios-build.yml), no Mac needed:
#   cmake -S archviz_ios -B build/archviz-ios -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64 \
#         -DMOLTENVK_LIBRARY=<libMoltenVK.a>
# The .app is unsigned; Sideloadly signs it on the PC with a free Apple ID and installs it on the iPad.
# The libraries (Diligent, the Lit renderer, the shared BrickIt code) come from port/, untouched: its targets are
# only built when ArchViz needs them (EXCLUDE_FROM_ALL), the BrickIt app of port/ is not built here.
cmake_minimum_required(VERSION 3.21)
project(ArchVizIPad CXX C OBJC OBJCXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(BRICKIT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
add_subdirectory(${BRICKIT_ROOT}/port port EXCLUDE_FROM_ALL)
set(E ${WZX_ENGINE_DIR}/src)

file(READ ${BRICKIT_ROOT}/VERSION ARCHVIZ_VERSION)
string(STRIP "${ARCHVIZ_VERSION}" ARCHVIZ_VERSION)
set(ARCHVIZ_BUILD "1" CACHE STRING "Build number (CFBundleVersion)")

# the sources of ArchViz.exe, without its Windows shell
file(GLOB ARCHVIZ_SOURCES ${BRICKIT_ROOT}/src/archviz/*.cpp)
list(FILTER ARCHVIZ_SOURCES EXCLUDE REGEX ".*Win\\.cpp$")

# shader sources read at run time by Diligent (compiled for the backend of the device), as port/
file(GLOB ARCHVIZ_SHADERS ${E}/vp3d/shaders/*.hlsl ${E}/vp3d/shaders/*.hlsli ${E}/vp3d/shaders/Shared.h ${E}/lit/shaders/*.hlsl)
set_source_files_properties(${ARCHVIZ_SHADERS} PROPERTIES MACOSX_PACKAGE_LOCATION shaders)
# the assets of build\bin on the PC that ArchViz reads: the fonts of the UI, the two skies (studio, sun)
file(GLOB ARCHVIZ_FONTS ${BRICKIT_ROOT}/assets/fonts/*)
set_source_files_properties(${ARCHVIZ_FONTS} PROPERTIES MACOSX_PACKAGE_LOCATION assets/fonts)
file(GLOB ARCHVIZ_HDRI ${BRICKIT_ROOT}/assets/hdri/*.hdr)
set_source_files_properties(${ARCHVIZ_HDRI} PROPERTIES MACOSX_PACKAGE_LOCATION assets/hdri)
# the app icon: loose PNGs at the root of the bundle (CFBundleIcons~ipad)
file(GLOB ARCHVIZ_ICONS ${CMAKE_CURRENT_SOURCE_DIR}/icons/AppIcon76x76*.png ${CMAKE_CURRENT_SOURCE_DIR}/icons/AppIcon83.5x83.5*.png)

add_executable(ArchViz MACOSX_BUNDLE main_ios.mm ${ARCHVIZ_SOURCES} ${ARCHVIZ_SHADERS} ${ARCHVIZ_FONTS} ${ARCHVIZ_HDRI} ${ARCHVIZ_ICONS})
set_target_properties(ArchViz PROPERTIES RESOURCE "${ARCHVIZ_ICONS}")
set_target_properties(ArchViz PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in
    MACOSX_BUNDLE_GUI_IDENTIFIER com.wzx.archviz
    MACOSX_BUNDLE_BUNDLE_NAME "ArchViz"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${ARCHVIZ_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${ARCHVIZ_BUILD}"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "2"
    XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "16.0"
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER com.wzx.archviz
    XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED NO)
set_source_files_properties(main_ios.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
target_include_directories(ArchViz PRIVATE ${BRICKIT_ROOT}/src/archviz ${BRICKIT_ROOT}/port)
if(NOT MSVC)
    target_compile_options(ArchViz PRIVATE -Wno-format-security)
endif()
target_link_libraries(ArchViz PRIVATE brickit_app Diligent-GraphicsEngineVk-static
    "-framework UIKit" "-framework QuartzCore" "-framework Metal" "-framework IOSurface" "-framework CoreGraphics"
    "-framework UniformTypeIdentifiers" "-framework MetricKit")
