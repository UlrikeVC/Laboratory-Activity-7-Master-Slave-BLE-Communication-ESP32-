#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

// Change only SLAVE_NAME between the two ESP32 DevKit boards.
#define SLAVE_NAME "BLE_SLAVE_2"
#define LED_GPIO GPIO_NUM_2

static const char *TAG = SLAVE_NAME;
static uint8_t own_addr_type;
static bool led_on;
static uint16_t cmd_value_handle;

// These UUIDs MUST exactly match the master's UUIDs.
// Service: 6f0a1234-2345-4567-89ab-cdef01234567
// Command: 6f0a1235-2345-4567-89ab-cdef01234567
static const ble_uuid128_t SERVICE_UUID = BLE_UUID128_INIT(
    0x67, 0x45, 0x23, 0x01, 0xef, 0xcd, 0xab, 0x89,
    0x67, 0x45, 0x45, 0x23, 0x34, 0x12, 0x0a, 0x6f);
static const ble_uuid128_t COMMAND_UUID = BLE_UUID128_INIT(
    0x67, 0x45, 0x23, 0x01, 0xef, 0xcd, 0xab, 0x89,
    0x67, 0x45, 0x45, 0x23, 0x35, 0x12, 0x0a, 0x6f);

static int gatt_access(uint16_t conn, uint16_t handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg) {
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        const char *state = led_on ? "ON" : "OFF";
        return os_mbuf_append(ctxt->om, state, strlen(state)) == 0
            ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR)
        return BLE_ATT_ERR_UNLIKELY;

    int len = OS_MBUF_PKTLEN(ctxt->om);
    if (len != 2 && len != 3)
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    char data[4] = {0};
    if (ble_hs_mbuf_to_flat(ctxt->om, data, sizeof(data) - 1, NULL) != 0)
        return BLE_ATT_ERR_UNLIKELY;

    if (strcmp(data, "ON") == 0) led_on = true;
    else if (strcmp(data, "OFF") == 0) led_on = false;
    else return BLE_ATT_ERR_UNLIKELY;

    gpio_set_level(LED_GPIO, led_on ? 1 : 0);
    ESP_LOGI(TAG, "Received %s from MASTER -> LED %s",
             data, led_on ? "ON" : "OFF");
    return 0;
}

static const struct ble_gatt_svc_def gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SERVICE_UUID.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            { .uuid = &COMMAND_UUID.u, .access_cb = gatt_access,
              .val_handle = &cmd_value_handle,
              .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE },
            { 0 }
        }
    },
    { 0 }
};

static int gap_event(struct ble_gap_event *event, void *arg);

static void advertise(void) {
    struct ble_hs_adv_fields fields = {0};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = (uint8_t *)SLAVE_NAME;
    fields.name_len = strlen(SLAVE_NAME);
    fields.name_is_complete = 1;
    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "Setting advertising data failed: %d", rc);
        return;
    }
    struct ble_gap_adv_params params = {0};
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER,
                           &params, gap_event, NULL);
    if (rc == 0) ESP_LOGI(TAG, "Advertising as %s...", SLAVE_NAME);
    else ESP_LOGE(TAG, "Advertising failed: %d", rc);
}

static int gap_event(struct ble_gap_event *event, void *arg) {
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0)
            ESP_LOGI(TAG, "MASTER connected (handle=%u)", event->connect.conn_handle);
        else {
            ESP_LOGW(TAG, "Connection failed; advertising again");
            advertise();
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGW(TAG, "MASTER disconnected; advertising again");
        led_on = false;
        gpio_set_level(LED_GPIO, 0);
        advertise();
        return 0;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        return 0;
    default:
        return 0;
    }
}

static void on_reset(int reason) {
    ESP_LOGE(TAG, "NimBLE host reset, reason=%d", reason);
}

static void on_sync(void) {
    ESP_ERROR_CHECK(ble_hs_util_ensure_addr(0));
    ESP_ERROR_CHECK(ble_hs_id_infer_auto(0, &own_addr_type));
    uint8_t addr[6] = {0};
    ble_hs_id_copy_addr(own_addr_type, addr, NULL);
    ESP_LOGI(TAG, "%s BLE MAC: %02X:%02X:%02X:%02X:%02X:%02X",
             SLAVE_NAME, addr[5], addr[4], addr[3], addr[2], addr[1], addr[0]);
    advertise();
}

static void nimble_host_task(void *param) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void app_main(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    gpio_config_t cfg = { .pin_bit_mask = (1ULL << LED_GPIO),
                          .mode = GPIO_MODE_OUTPUT,
                          .pull_up_en = GPIO_PULLUP_DISABLE,
                          .pull_down_en = GPIO_PULLDOWN_DISABLE,
                          .intr_type = GPIO_INTR_DISABLE };
    ESP_ERROR_CHECK(gpio_config(&cfg));
    ESP_ERROR_CHECK(gpio_set_level(LED_GPIO, 0));
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_svc_gap_device_name_set(SLAVE_NAME));
    int rc = ble_gatts_count_cfg(gatt_svcs);
    if (rc != 0) ESP_LOGE(TAG, "ble_gatts_count_cfg failed rc=%d", rc);
    ESP_ERROR_CHECK(rc == 0 ? ESP_OK : ESP_FAIL);
    rc = ble_gatts_add_svcs(gatt_svcs);
    ESP_ERROR_CHECK(rc == 0 ? ESP_OK : ESP_FAIL);
    nimble_port_freertos_init(nimble_host_task);
    ESP_LOGI(TAG, "%s ready. GPIO2 -> 220 ohm -> LED anode; cathode -> GND.", SLAVE_NAME);
}
