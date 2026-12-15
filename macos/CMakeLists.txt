include(FetchContent)
FetchContent_Declare(AppleAudioUnitSDK
    GIT_REPOSITORY https://github.com/apple/AudioUnitSDK.git
    GIT_TAG bd98b31feff57a15989fcfab4cd86dc63382b1ac)
FetchContent_MakeAvailable(AppleAudioUnitSDK)

find_library(CORE_FOUNDATION CoreFoundation REQUIRED)
find_library(CORE_AUDIO CoreAudio REQUIRED)
find_library(FOUNDATION Foundation REQUIRED)
find_library(IOKIT IOKit REQUIRED)
find_library(APPKIT AppKit REQUIRED)
find_library(SERVICE_MANAGEMENT ServiceManagement REQUIRED)
enable_language(OBJCXX)

set(NOMMO_CODESIGN_IDENTITY "-" CACHE STRING "Code signing identity for the app and plug-ins")
set(au_sdk_sources "${appleaudiounitsdk_SOURCE_DIR}/src/AudioUnitSDK")
add_library(nommo_audio_unit_sdk STATIC
    "${au_sdk_sources}/AUBase.cpp"
    "${au_sdk_sources}/AUBuffer.cpp"
    "${au_sdk_sources}/AUBufferAllocator.cpp"
    "${au_sdk_sources}/AUInputElement.cpp"
    "${au_sdk_sources}/AUOutputElement.cpp"
    "${au_sdk_sources}/AUPlugInDispatch.cpp"
    "${au_sdk_sources}/AUScopeElement.cpp"
    "${au_sdk_sources}/ComponentBase.cpp")
target_include_directories(nommo_audio_unit_sdk SYSTEM PUBLIC "${appleaudiounitsdk_SOURCE_DIR}/include")
target_compile_features(nommo_audio_unit_sdk PUBLIC cxx_std_23)
target_compile_definitions(nommo_audio_unit_sdk PUBLIC AUSDK_HAVE_UI=0)
target_link_libraries(nommo_audio_unit_sdk PUBLIC ${AUDIO_TOOLBOX} ${CORE_FOUNDATION})

function(nommo_finish_bundle target plist)
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${plist}")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy "${plist}" "$<TARGET_BUNDLE_DIR:${target}>/Contents/Info.plist"
        COMMAND /usr/bin/plutil -lint "$<TARGET_BUNDLE_DIR:${target}>/Contents/Info.plist"
        COMMAND /usr/bin/codesign --force --sign "${NOMMO_CODESIGN_IDENTITY}" "$<TARGET_BUNDLE_DIR:${target}>"
        VERBATIM)
endfunction()

add_library(nommo_thx_component MODULE NommoSpatialAudioUnit.cpp)
target_link_libraries(nommo_thx_component PRIVATE thx_render_bridge nommo_audio_unit_sdk)
set_target_properties(nommo_thx_component PROPERTIES
    BUNDLE TRUE BUNDLE_EXTENSION component
    PREFIX "" OUTPUT_NAME NommoTHX CXX_VISIBILITY_PRESET hidden)
nommo_finish_bundle(nommo_thx_component "${CMAKE_CURRENT_SOURCE_DIR}/AudioUnitInfo.plist")

FetchContent_Declare(libASPL
    GIT_REPOSITORY https://github.com/gavv/libASPL.git
    GIT_TAG 47f688ed6bb637ab8b7f4b36864734b2b1f69b6b
    SOURCE_SUBDIR nommo-unused)
FetchContent_MakeAvailable(libASPL)
function(nommo_add_aspl)
    set(BUILD_TESTING OFF)
    add_subdirectory("${libaspl_SOURCE_DIR}" "${libaspl_BINARY_DIR}" EXCLUDE_FROM_ALL)
endfunction()
nommo_add_aspl()

add_library(nommo_virtual_device MODULE NommoVirtualDevice.cpp)
target_compile_features(nommo_virtual_device PRIVATE cxx_std_20)
target_link_libraries(nommo_virtual_device PRIVATE libASPL ${CORE_AUDIO})
set_target_properties(nommo_virtual_device PROPERTIES
    BUNDLE TRUE BUNDLE_EXTENSION driver
    PREFIX "" OUTPUT_NAME NommoTHXVirtualDevice CXX_VISIBILITY_PRESET hidden)
nommo_finish_bundle(nommo_virtual_device "${CMAKE_CURRENT_SOURCE_DIR}/DriverInfo.plist")

add_executable(nommo_settings MACOSX_BUNDLE NommoSettings.mm NommoRouting.mm)
set_target_properties(nommo_settings PROPERTIES OUTPUT_NAME "Nommo THX"
    OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
target_compile_options(nommo_settings PRIVATE -fobjc-arc)
target_link_libraries(nommo_settings PRIVATE thx_render_bridge
    ${APPKIT} ${FOUNDATION} ${CORE_AUDIO} ${IOKIT} ${SERVICE_MANAGEMENT})
nommo_finish_bundle(nommo_settings "${CMAKE_CURRENT_SOURCE_DIR}/AppInfo.plist")

add_custom_target(nommo_pkg
    COMMAND "/bin/bash" "${CMAKE_CURRENT_SOURCE_DIR}/package.sh"
        "$<TARGET_BUNDLE_DIR:nommo_settings>" "$<TARGET_BUNDLE_DIR:nommo_thx_component>"
        "$<TARGET_BUNDLE_DIR:nommo_virtual_device>" "${appleaudiounitsdk_SOURCE_DIR}" "${libaspl_SOURCE_DIR}"
        "${NOMMO_CODESIGN_IDENTITY}" "${CMAKE_BINARY_DIR}/NommoTHX-0.1.0-arm64.pkg"
    DEPENDS nommo_settings nommo_thx_component nommo_virtual_device
    VERBATIM)

if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_executable(virtual_device_test virtual_device_test.cpp)
    target_compile_features(virtual_device_test PRIVATE cxx_std_20)
    target_link_libraries(virtual_device_test PRIVATE ${CORE_AUDIO} ${CORE_FOUNDATION})
    add_executable(audio_unit_test audio_unit_test.cpp)
    target_link_libraries(audio_unit_test PRIVATE thx_render_bridge ${CORE_FOUNDATION})
    add_test(NAME audio_unit
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/audio_unit_fixture.py"
            "$<TARGET_FILE:audio_unit_test>" "$<TARGET_BUNDLE_DIR:nommo_thx_component>")
endif()
