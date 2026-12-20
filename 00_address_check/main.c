#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

static void on_sync(void) {
    ESP_ERROR_CHECK(ble_hs_util_ensure_addr(0));
    uint8_t type;
    ESP_ERROR_CHECK(ble_hs_id_infer_auto(0, &type));
    uint8_t address[6];
    ESP_ERROR_CHECK(ble_hs_id_copy_addr(type, address, NULL));
    ESP_LOGI("ADDRESS_CHECK", "BLE MAC = %02X:%02X:%02X:%02X:%02X:%02X",
             address[5], address[4], address[3], address[2], address[1], address[0]);
}
static void host_task(void *arg) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}
void app_main(void) {
    esp_err_t rc = nvs_flash_init();
    if (rc == ESP_ERR_NVS_NO_FREE_PAGES || rc == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        rc = nvs_flash_init();
    }
    ESP_ERROR_CHECK(rc);
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = on_sync;
    nimble_port_freertos_init(host_task);
}
