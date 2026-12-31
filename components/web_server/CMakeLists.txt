idf_component_register(
    SRCS "web_server.c" "api_handlers.c" "api_json.c" "profile_json.c" "auth_helpers.c" "ws_handler.c" "notification_task.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server spiffs cjson esp_driver_tsens firing_engine thermocouple safety pid_control
             cone_table history esp_http_client app_update app_config wifi_manager ota device_log
)
