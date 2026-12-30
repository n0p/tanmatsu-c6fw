idf_build_get_property(idf_target IDF_TARGET)
if("${idf_target}" STREQUAL "esp32p4")
list(APPEND extra_requires esp-hosted-tanmatsu)
endif()

idf_component_register(
	SRCS
		"main.c"
		"c6_flash.c"
		"images.c"
		"net.c"
		"sd.c"
		"ui.c"
	PRIV_REQUIRES
		esp_lcd
		nvs_flash
		badge-bsp
		tanmatsu-wifi
		esptool
		puff
		esp_driver_uart
		esp_driver_gpio
		esp_timer
		esp_hw_support
		esp_http_client
		esp-tls
		mbedtls
		esp_wifi
		esp_netif
		esp_event
		driver
		sdmmc
		esp_driver_sdmmc
		esp_driver_sd_intf
		fatfs
		wear_levelling
		${extra_requires}
	INCLUDE_DIRS
		"."
)
