cmake_minimum_required(VERSION 3.20.0)

# =============================================================================
# SPI role selection
#
# Pass ONE argument to select the firmware image for each DK:
#
#   DK A (master):  -DSPI_ROLE=master   (also the default if omitted)
#   DK B (slave):   -DSPI_ROLE=slave
#
# In nRF Connect for VS Code → Add Build Configuration → Extra CMake arguments:
#   DK A:  -DSPI_ROLE=master
#   DK B:  -DSPI_ROLE=slave
#
# This sets EXTRA_CONF_FILE and EXTRA_DTC_OVERLAY_FILE here in CMake,
# before find_package(Zephyr), which is the correct place to set them.
# It avoids the quoting issue that arises when two -D flags are passed
# through the VS Code extension's "Extra CMake arguments" field.
# =============================================================================

if("${SPI_ROLE}" STREQUAL "slave")
  message(STATUS "SPI role: SLAVE (DK B)")
  list(APPEND EXTRA_CONF_FILE      ${CMAKE_CURRENT_SOURCE_DIR}/prj_spi_slave.conf)
  list(APPEND EXTRA_DTC_OVERLAY_FILE ${CMAKE_CURRENT_SOURCE_DIR}/boards/spi_role_slave.overlay)
else()
  message(STATUS "SPI role: MASTER (DK A)")
  list(APPEND EXTRA_CONF_FILE      ${CMAKE_CURRENT_SOURCE_DIR}/prj_spi_master.conf)
endif()

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project(max3010x_logger)

# --- Sources always compiled -----------------------------------------------
target_sources(app PRIVATE main.c)

# --- DK A: SPI master + I2C sensor -----------------------------------------
if(CONFIG_APP_SPI_ROLE_MASTER)
  target_sources(app PRIVATE
    i2c_tour.c
    spi_tour.c
  )
endif()

# --- DK B: SPI slave --------------------------------------------------------
if(CONFIG_APP_SPI_ROLE_SLAVE)
  target_sources(app PRIVATE
    spi_slave.c
  )
endif()
