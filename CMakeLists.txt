# Zephyr module entry point. PlatformIO and the Arduino IDE read library.json
# and library.properties and ignore this file.
if(CONFIG_SPPRO)
  zephyr_library()
  zephyr_library_sources(
    src/sppro_core.c
    src/md5.c
    zephyr/src/sppro_zephyr.c
  )
  zephyr_library_sources_ifdef(CONFIG_SPPRO_SHELL zephyr/src/sppro_shell.c)
  zephyr_include_directories(src zephyr/include)
  # The core header sizes its frame buffers from this, and applications
  # include that header too, so the limit is set for the whole build.
  zephyr_compile_definitions(SPPRO_MAX_WORDS=${CONFIG_SPPRO_MAX_WORDS})
endif()
