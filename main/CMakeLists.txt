idf_component_register(SRCS "main.c" "settings.c" "wifi_mgr.c" "moode.c" "ui.c" "logo_img.c" "cover.c" "imu.c"
                       INCLUDE_DIRS "."
                       EMBED_FILES "fonts/inter_sb.ttf")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-format-truncation)
