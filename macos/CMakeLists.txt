include(FetchContent)
FetchContent_Declare(AppleAudioUnitSDK
    GIT_REPOSITORY https://github.com/apple/AudioUnitSDK.git
    GIT_TAG bd98b31feff57a15989fcfab4cd86dc63382b1ac)
FetchContent_MakeAvailable(AppleAudioUnitSDK)

find_library(CORE_FOUNDATION CoreFoundation REQUIRED)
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

set(au_plist "${CMAKE_CURRENT_SOURCE_DIR}/AudioUnitInfo.plist")
add_library(nommo_thx_component MODULE NommoSpatialAudioUnit.cpp)
target_link_libraries(nommo_thx_component PRIVATE thx_render_bridge nommo_audio_unit_sdk)
set_target_properties(nommo_thx_component PROPERTIES
    BUNDLE TRUE BUNDLE_EXTENSION component
    PREFIX "" OUTPUT_NAME NommoTHX CXX_VISIBILITY_PRESET hidden
    LINK_DEPENDS "${au_plist}")
add_custom_command(TARGET nommo_thx_component POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy "${au_plist}" "$<TARGET_BUNDLE_DIR:nommo_thx_component>/Contents/Info.plist"
    COMMAND /usr/bin/plutil -lint "$<TARGET_BUNDLE_DIR:nommo_thx_component>/Contents/Info.plist"
    COMMAND /usr/bin/codesign --force --sign - "$<TARGET_BUNDLE_DIR:nommo_thx_component>"
    VERBATIM)

if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_executable(audio_unit_test audio_unit_test.cpp)
    target_link_libraries(audio_unit_test PRIVATE thx_render_bridge ${CORE_FOUNDATION})
    add_test(NAME audio_unit
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/audio_unit_fixture.py"
            "$<TARGET_FILE:audio_unit_test>" "$<TARGET_BUNDLE_DIR:nommo_thx_component>")
endif()
