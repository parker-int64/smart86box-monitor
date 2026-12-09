set(S86_APPS
    l1_benchmark
    l1_confetti
    l1_thinking_orb
    l1_dynamic_island
    l3_meters
    l3_settings
    l1_m3_chat
    l1_cover_flow
)

set(S86_APP_ENTRY_l1_benchmark GetL1BenchmarkApp)
set(S86_APP_ENTRY_l1_confetti GetL1ConfettiApp)
set(S86_APP_ENTRY_l1_thinking_orb GetL1ThinkingOrbApp)
set(S86_APP_ENTRY_l1_dynamic_island GetL1DynamicIslandApp)
set(S86_APP_ENTRY_l3_meters GetL3MetersApp)
set(S86_APP_ENTRY_l3_settings GetL3SettingsApp)
set(S86_APP_ENTRY_l1_m3_chat GetL1M3ChatApp)
set(S86_APP_ENTRY_l1_cover_flow GetL1CoverFlowApp)

set(S86_APP_SRCS)
set(S86_APP_INCLUDE_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/ui"
    "${CMAKE_CURRENT_LIST_DIR}/../third_party/mooncake_ui/examples")
foreach(app ${S86_APPS})
  file(GLOB app_srcs "${CMAKE_CURRENT_LIST_DIR}/ui/apps/${app}/*.cc")
  list(REMOVE_ITEM app_srcs "${CMAKE_CURRENT_LIST_DIR}/ui/apps/${app}/app.cc")
  list(APPEND S86_APP_SRCS ${app_srcs})
  list(APPEND S86_APP_INCLUDE_DIRS
      "${CMAKE_CURRENT_LIST_DIR}/ui/apps/${app}"
      "${CMAKE_CURRENT_LIST_DIR}/ui/apps/${app}/generated")
endforeach()

idf_component_register(
    SRCS
        "app_main.c"
        "board_i2c.c"
        "display.c"
        "touch.c"
        "audio.c"
        "net.c"
        "wifi_creds.c"
        "prov_softap.c"
        "prov_web.c"
        "prov_dns.c"
        "hosted_ota.c"
        "ui/board_display.cc"
        "ui/example_host.cc"
        ${S86_APP_SRCS}
    INCLUDE_DIRS "." ${S86_APP_INCLUDE_DIRS}
    REQUIRES
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_i2s
        esp_driver_ledc
        esp_driver_ppa
        esp_mm
        esp_lcd
        esp_hw_support
        esp_event
        esp_codec_dev
        esp_netif
        esp_wifi
        network_provisioning
        esp_http_server
        esp_driver_uart
        esp_hosted
        esp_partition
        bootloader_support
        esp_http_client
        nvs_flash
        esp_timer
        log
        mooncake_ui
)

# Cover Flow: portrait shell chrome off, shelf cache off (measured: cache made
# the one-off init 16 s and did not reduce the per-frame cost).
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    MCUI_COVER_FLOW_SHELL_CHROME=0
    MCUI_COVER_FLOW_SHELF_CACHE=0)

target_compile_options(${COMPONENT_LIB} PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions;-fno-rtti;-std=gnu++20>)
