cmake_minimum_required(VERSION 3.16)
project(OpenRGBFixedRegressionTests LANGUAGES CXX)

enable_testing()
find_package(Threads REQUIRED)
option(OPENRGB_FIXED_SANITIZERS "Enable address and undefined-behavior sanitizers" OFF)
option(OPENRGB_FIXED_TSAN "Enable the thread sanitizer" OFF)
if(OPENRGB_FIXED_SANITIZERS AND OPENRGB_FIXED_TSAN)
    message(FATAL_ERROR "The address and thread sanitizers cannot be combined")
endif()
get_filename_component(OPENRGB_SOURCE "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

if(WIN32)
    add_executable(windows_device_timing windows_device_timing.cpp)
    list(APPEND windows_tests windows_device_timing)
    add_executable(windows_notifications windows_notifications.cpp
        "${OPENRGB_SOURCE}/Controllers/LogitechController/LogitechLightspeedController/LightspeedNotifications_Windows.cpp")
    target_link_libraries(windows_notifications PRIVATE hid)
    list(APPEND windows_tests windows_notifications)
endif()
add_executable(device_enumeration device_enumeration.cpp)
if(WIN32)
    target_sources(device_enumeration PRIVATE "${OPENRGB_SOURCE}/USBDetection_Windows.cpp")
    target_include_directories(device_enumeration PRIVATE "${OPENRGB_SOURCE}/dependencies/libusb-1.0.27/include")
endif()
add_executable(spd_detection
    spd_detection.cpp
    "${OPENRGB_SOURCE}/i2c_smbus/i2c_smbus.cpp"
    "${OPENRGB_SOURCE}/SPDAccessor/DDR4DirectAccessor.cpp"
    "${OPENRGB_SOURCE}/SPDAccessor/DDR5DirectAccessor.cpp"
    "${OPENRGB_SOURCE}/SPDAccessor/SPDAccessor.cpp"
    "${OPENRGB_SOURCE}/SPDAccessor/SPDDetector.cpp"
    "${OPENRGB_SOURCE}/SPDAccessor/SPDWrapper.cpp")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(spd_detection PRIVATE
        "${OPENRGB_SOURCE}/SPDAccessor/EE1004Accessor_Linux.cpp"
        "${OPENRGB_SOURCE}/SPDAccessor/SPD5118Accessor_Linux.cpp")
endif()
target_include_directories(spd_detection PRIVATE "${OPENRGB_SOURCE}/SPDAccessor" "${OPENRGB_SOURCE}/i2c_smbus")

add_executable(logitech_receiver_lifetime
    logitech_receiver_lifetime.cpp
    "${OPENRGB_SOURCE}/Controllers/LogitechController/LogitechProtocolCommon.cpp")
add_executable(device_worker_lifetime
    device_worker_lifetime.cpp
    "${OPENRGB_SOURCE}/RGBController/RGBController.cpp")
add_executable(device_worker_notifications
    device_worker_notifications.cpp
    "${OPENRGB_SOURCE}/RGBController/RGBController.cpp")
add_executable(corsair_v2_keepalive
    corsair_v2_keepalive.cpp
    "${OPENRGB_SOURCE}/RGBController/RGBController.cpp"
    "${OPENRGB_SOURCE}/Controllers/CorsairPeripheralV2Controller/RGBController_CorsairV2Hardware.cpp"
    "${OPENRGB_SOURCE}/RGBController/RGBControllerKeyNames.cpp"
    "${OPENRGB_SOURCE}/KeyboardLayoutManager/KeyboardLayoutManager.cpp")
add_executable(corsair_v2_drain
    corsair_v2_drain.cpp
    "${OPENRGB_SOURCE}/Controllers/CorsairPeripheralV2Controller/CorsairPeripheralV2Controller.cpp"
    "${OPENRGB_SOURCE}/StringUtils.cpp")
add_executable(corsair_v2_packet
    corsair_v2_packet.cpp
    "${OPENRGB_SOURCE}/Controllers/CorsairPeripheralV2Controller/CorsairPeripheralV2Controller.cpp"
    "${OPENRGB_SOURCE}/Controllers/CorsairPeripheralV2Controller/CorsairPeripheralV2HardwareController.cpp"
    "${OPENRGB_SOURCE}/StringUtils.cpp")
add_executable(corsair_v2_endpoint
    corsair_v2_endpoint.cpp
    "${OPENRGB_SOURCE}/Controllers/CorsairPeripheralV2Controller/CorsairPeripheralV2Controller.cpp"
    "${OPENRGB_SOURCE}/StringUtils.cpp")
add_executable(log_manager
    log_manager.cpp
    "${OPENRGB_SOURCE}/LogManager.cpp")
target_compile_definitions(log_manager PRIVATE VERSION_STRING="fixture" GIT_COMMIT_ID="fixture" GIT_COMMIT_DATE="fixture")
add_executable(logitech_receiver_watcher
    logitech_receiver_watcher.cpp
    "${OPENRGB_SOURCE}/Controllers/LogitechController/LogitechLightspeedController/LogitechLightspeedReceiverWatcher.cpp")
add_executable(logitech_receiver_enumeration
    logitech_receiver_enumeration.cpp
    "${OPENRGB_SOURCE}/Controllers/LogitechController/LogitechProtocolCommon.cpp")
add_executable(background_worker
    background_worker.cpp)
add_executable(network_client
    network_client.cpp
    "${OPENRGB_SOURCE}/NetworkClient.cpp"
    "${OPENRGB_SOURCE}/NetworkProtocol.cpp"
    "${OPENRGB_SOURCE}/net_port/net_port.cpp"
    "${OPENRGB_SOURCE}/RGBController/RGBController.cpp"
    "${OPENRGB_SOURCE}/RGBController/RGBController_Dummy.cpp"
    "${OPENRGB_SOURCE}/RGBController/RGBController_Network.cpp")
target_include_directories(network_client PRIVATE "${OPENRGB_SOURCE}/net_port")
if(WIN32)
    target_compile_definitions(network_client PRIVATE WIN32 WIN32_LEAN_AND_MEAN)
    target_link_libraries(network_client PRIVATE ws2_32)
endif()
add_executable(logitech_connection_query
    logitech_connection_query.cpp
    "${OPENRGB_SOURCE}/Controllers/LogitechController/LogitechProtocolCommon.cpp")
add_executable(logitech_lightspeed_modes
    logitech_lightspeed_modes.cpp
    "${OPENRGB_SOURCE}/RGBController/RGBController.cpp"
    "${OPENRGB_SOURCE}/StringUtils.cpp"
    "${OPENRGB_SOURCE}/Controllers/LogitechController/LogitechProtocolCommon.cpp"
    "${OPENRGB_SOURCE}/Controllers/LogitechController/LogitechLightspeedController/LogitechLightspeedController.cpp"
    "${OPENRGB_SOURCE}/Controllers/LogitechController/LogitechLightspeedController/RGBController_LogitechLightspeed.cpp")
add_executable(logitech_lighting_control
    logitech_lighting_control.cpp
    "${OPENRGB_SOURCE}/Controllers/LogitechController/LogitechProtocolCommon.cpp")

foreach(test_target IN ITEMS ${windows_tests} device_enumeration spd_detection network_client logitech_receiver_lifetime device_worker_lifetime device_worker_notifications corsair_v2_keepalive corsair_v2_drain corsair_v2_packet corsair_v2_endpoint log_manager logitech_lighting_control background_worker logitech_receiver_watcher logitech_receiver_enumeration logitech_connection_query logitech_lightspeed_modes)
    target_compile_features(${test_target} PRIVATE cxx_std_17)
    target_include_directories(${test_target} PRIVATE
        "${OPENRGB_SOURCE}"
        "${OPENRGB_SOURCE}/RGBController"
        "${OPENRGB_SOURCE}/Controllers/LogitechController"
        "${OPENRGB_SOURCE}/Controllers/LogitechController/LogitechLightspeedController"
        "${OPENRGB_SOURCE}/Controllers/CorsairPeripheralV2Controller"
        "${OPENRGB_SOURCE}/KeyboardLayoutManager"
        "${OPENRGB_SOURCE}/dependencies/hidapi-win/include"
        "${OPENRGB_SOURCE}/dependencies/json")
    target_compile_definitions(${test_target} PRIVATE HID_API_NO_EXPORT_DEFINE)
    target_link_libraries(${test_target} PRIVATE Threads::Threads)
    if(WIN32 AND test_target MATCHES "^(windows_device_timing|logitech_lightspeed_modes|corsair_v2_keepalive)$")
        target_sources(${test_target} PRIVATE "${OPENRGB_SOURCE}/startup/DeviceTiming_Windows.cpp")
        target_link_libraries(${test_target} PRIVATE winmm)
    endif()
    if(MSVC)
        target_compile_options(${test_target} PRIVATE /UNDEBUG)
    else()
        target_compile_options(${test_target} PRIVATE -UNDEBUG)
    endif()
    if(OPENRGB_FIXED_SANITIZERS)
        if(MSVC OR NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            message(FATAL_ERROR "Sanitizers require GCC or Clang on a Unix host")
        endif()
        target_compile_options(${test_target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${test_target} PRIVATE -fsanitize=address,undefined)
    endif()
    if(OPENRGB_FIXED_TSAN)
        target_compile_definitions(${test_target} PRIVATE OPENRGB_FIXED_TSAN)
        if(MSVC OR NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            message(FATAL_ERROR "The thread sanitizer requires GCC or Clang on a Unix host")
        endif()
        target_compile_options(${test_target} PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
        target_link_options(${test_target} PRIVATE -fsanitize=thread)
    endif()
    if(NOT test_target MATCHES "^(corsair_v2_endpoint|log_manager|corsair_v2_keepalive|corsair_v2_drain|device_worker_notifications|logitech_lighting_control|logitech_receiver_watcher|logitech_receiver_enumeration|logitech_connection_query)$")
        add_test(NAME ${test_target} COMMAND ${test_target})
        set_tests_properties(${test_target} PROPERTIES TIMEOUT 20)
    endif()
endforeach()

# Make initialization regressions deterministic instead of relying on the
# contents of previously used stack memory. This applies only to the fixture.
if(NOT MSVC)
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag("-ftrivial-auto-var-init=pattern" OPENRGB_FIXED_AUTO_VAR_INIT)
    if(OPENRGB_FIXED_AUTO_VAR_INIT)
        target_compile_options(corsair_v2_drain PRIVATE -ftrivial-auto-var-init=pattern)
    endif()
endif()

foreach(drain_case IN ITEMS error flood)
    add_test(NAME corsair_drain_${drain_case} COMMAND corsair_v2_drain ${drain_case})
    set_tests_properties(corsair_drain_${drain_case} PROPERTIES TIMEOUT 20)
endforeach()

add_test(NAME corsair_initialization COMMAND corsair_v2_drain init)
set_tests_properties(corsair_initialization PROPERTIES TIMEOUT 20)

foreach(corsair_case IN ITEMS stop serialize arming pending)
    add_test(NAME corsair_keepalive_${corsair_case} COMMAND corsair_v2_keepalive ${corsair_case})
    set_tests_properties(corsair_keepalive_${corsair_case} PROPERTIES TIMEOUT 20)
endforeach()

foreach(worker_case IN ITEMS wake wake_default reentry coalesce ordering ordering_default reset_after stop stop_default contention profile profile_effect profile_invalid profile_empty)
    add_test(NAME device_worker_${worker_case} COMMAND device_worker_notifications ${worker_case})
    set_tests_properties(device_worker_${worker_case} PROPERTIES TIMEOUT 20)
endforeach()

foreach(lighting_case IN ITEMS static mode color power power_control power_changed power_retry slow_ack replies short_ack stale selector queue_boundary queue_busy errors short write timeout legacy shared control_read power_read init_locked init_slow init_8070 init_8070_slow init_8070_unrelated)
    add_test(NAME logitech_lighting_${lighting_case} COMMAND logitech_lighting_control ${lighting_case})
    set_tests_properties(logitech_lighting_${lighting_case} PROPERTIES TIMEOUT 20)
endforeach()

foreach(watcher_case IN ITEMS late_create create_retry create_retry_forever create_retry_link_down receiver_lost receiver_recovers contention contention_repaint repaint_keeps_poll shared_reads shared_link_down pending_linked unknown_slot asleep malformed link_reapply power_return periodic_repaint no_periodic_for_effect no_repaint_in_power_save poll_reapply quiet backoff backoff_long_poll unsupported link_down stop)
    add_test(NAME logitech_watcher_${watcher_case} COMMAND logitech_receiver_watcher ${watcher_case})
    set_tests_properties(logitech_watcher_${watcher_case} PROPERTIES TIMEOUT 20)
    if(NOT watcher_case MATCHES "^shared_")
        add_test(NAME logitech_events_${watcher_case} COMMAND logitech_receiver_watcher ${watcher_case} events)
        set_tests_properties(logitech_events_${watcher_case} PROPERTIES TIMEOUT 20)
    endif()
endforeach()

foreach(enumeration_case IN ITEMS normal boot_order asleep stale_reply enable_notifications)
    add_test(NAME logitech_enumeration_${enumeration_case} COMMAND logitech_receiver_enumeration ${enumeration_case})
    set_tests_properties(logitech_enumeration_${enumeration_case} PROPERTIES TIMEOUT 20)
endforeach()

foreach(connection_case IN ITEMS connected error unrelated silent flood drain retry_drain)
    add_test(NAME logitech_connection_${connection_case} COMMAND logitech_connection_query ${connection_case})
    set_tests_properties(logitech_connection_${connection_case} PROPERTIES TIMEOUT 20)
endforeach()

foreach(log_case IN ITEMS singleton buffered filtered console stdout critical disabled disabled_console failed_file failed_file_console)
    add_test(NAME log_manager_${log_case} COMMAND log_manager ${log_case})
    set_tests_properties(log_manager_${log_case} PROPERTIES TIMEOUT 20)
endforeach()

foreach(endpoint_case IN ITEMS hardware_mode busy busy_forever busy_fallback silent silent_fallback timeout read_error write_error short_write stale short_reply flood fallback_1 fallback_5 fallback_6 max_report)
    add_test(NAME corsair_endpoint_${endpoint_case} COMMAND corsair_v2_endpoint ${endpoint_case})
    set_tests_properties(corsair_endpoint_${endpoint_case} PROPERTIES TIMEOUT 20)
endforeach()
