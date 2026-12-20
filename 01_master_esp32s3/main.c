#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"

// ESP32-S3 MASTER. Button between GPIO4 and GND (internal pull-up enabled).
#define BUTTON_GPIO GPIO_NUM_4
#define NUM_SLAVES 2
#define NO_CONN BLE_HS_CONN_HANDLE_NONE

static const char *TAG = "BLE_MASTER";

// Shared by both slaves. UUID bytes are in NimBLE's little-endian order.
// Human-readable service: 6f0a1234-2345-4567-89ab-cdef01234567
// Human-readable characteristic: 6f0a1235-2345-4567-89ab-cdef01234567
static const ble_uuid128_t SERVICE_UUID = BLE_UUID128_INIT(
    0x67, 0x45, 0x23, 0x01, 0xef, 0xcd, 0xab, 0x89,
    0x67, 0x45, 0x45, 0x23, 0x34, 0x12, 0x0a, 0x6f);
static const ble_uuid128_t COMMAND_UUID = BLE_UUID128_INIT(
    0x67, 0x45, 0x23, 0x01, 0xef, 0xcd, 0xab, 0x89,
    0x67, 0x45, 0x45, 0x23, 0x35, 0x12, 0x0a, 0x6f);

typedef enum { DISCONNECTED, CONNECTING, DISCOVERING, READY } peer_state_t;
typedef struct {
    const char *name;
    peer_state_t state;
    uint16_t conn;
    uint16_t svc_start;
    uint16_t svc_end;
    uint16_t cmd_handle;
} peer_t;

static peer_t peers[NUM_SLAVES] = {
    { .name = "BLE_SLAVE_1", .state = DISCONNECTED, .conn = NO_CONN },
    { .name = "BLE_SLAVE_2", .state = DISCONNECTED, .conn = NO_CONN },
};
static uint8_t own_addr_type;
static volatile bool led_on = false;
static int gap_event(struct ble_gap_event *event, void *arg);
static void start_scan(void);

static void reset_peer(peer_t *p) {
    p->state = DISCONNECTED;
    p->conn = NO_CONN;
    p->svc_start = 0;
    p->svc_end = 0;
    p->cmd_handle = 0;
}

static bool has_pending_connection(void) {
    for (int i = 0; i < NUM_SLAVES; ++i)
        if (peers[i].state == CONNECTING) return true;
    return false;
}

static bool needs_another_slave(void) {
    for (int i = 0; i < NUM_SLAVES; ++i)
        if (peers[i].state == DISCONNECTED) return true;
    return false;
}

static int write_done(uint16_t conn, const struct ble_gatt_error *error,
                      struct ble_gatt_attr *attr, void *arg) {
    peer_t *p = (peer_t *)arg;
    if (error->status == 0)
        ESP_LOGI(TAG, "%s acknowledged command (conn=%u)", p->name, conn);
    else
        ESP_LOGW(TAG, "%s write failed, status=%d", p->name, error->status);
    return 0;
}

static void send_state(peer_t *p) {
    if (p->state != READY) return;
    const char *cmd = led_on ? "ON" : "OFF";
    int rc = ble_gattc_write_flat(p->conn, p->cmd_handle,
                                  cmd, (uint16_t)strlen(cmd), write_done, p);
    if (rc == 0)
        ESP_LOGI(TAG, "Sent %s to %s", cmd, p->name);
    else
        ESP_LOGW(TAG, "Cannot send to %s, rc=%d", p->name, rc);
}

static int chr_discovered(uint16_t conn, const struct ble_gatt_error *error,
                          const struct ble_gatt_chr *chr, void *arg) {
    peer_t *p = (peer_t *)arg;
    if (error->status == 0 && chr) {
        p->cmd_handle = chr->val_handle;
        return 0;
    }
    if (error->status == BLE_HS_EDONE && p->cmd_handle) {
        p->state = READY;
        ESP_LOGI(TAG, "%s READY! Connected; command handle=%u", p->name, p->cmd_handle);
        send_state(p);  // Synchronize newly connected slave with current LED state.
        start_scan();  // Find the other slave, if not connected yet.
    } else {
        ESP_LOGE(TAG, "Characteristic discovery failed for %s (%d)",
                 p->name, error->status);
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    }
    return 0;
}

static int svc_discovered(uint16_t conn, const struct ble_gatt_error *error,
                          const struct ble_gatt_svc *svc, void *arg) {
    peer_t *p = (peer_t *)arg;
    if (error->status == 0 && svc) {
        p->svc_start = svc->start_handle;
        p->svc_end = svc->end_handle;
        return 0;
    }
    if (error->status == BLE_HS_EDONE && p->svc_start) {
        int rc = ble_gattc_disc_chrs_by_uuid(conn, p->svc_start, p->svc_end,
                            &COMMAND_UUID.u, chr_discovered, p);
        if (rc == 0) return 0;
        ESP_LOGE(TAG, "Characteristic discovery start failed: %d", rc);
    } else {
        ESP_LOGE(TAG, "Service discovery failed for %s (%d)",
                 p->name, error->status);
    }
    ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    return 0;
}

static void start_scan(void) {
    if (!needs_another_slave() || has_pending_connection() || ble_gap_disc_active())
        return;
    struct ble_gap_disc_params params = {0};
    params.passive = 0;              // Active scan allows scan-response names too.
    params.filter_duplicates = 1;
    int rc = ble_gap_disc(own_addr_type, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc == 0) ESP_LOGI(TAG, "Scanning for BLE_SLAVE_1 / BLE_SLAVE_2...");
    else ESP_LOGW(TAG, "Unable to start scan, rc=%d", rc);
}

static int gap_event(struct ble_gap_event *event, void *arg) {
    peer_t *p = (peer_t *)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        const struct ble_gap_disc_desc *d = &event->disc;
        if (d->event_type != BLE_HCI_ADV_RPT_EVTYPE_ADV_IND &&
            d->event_type != BLE_HCI_ADV_RPT_EVTYPE_DIR_IND) return 0;
        struct ble_hs_adv_fields f;
        if (ble_hs_adv_parse_fields(&f, d->data, d->length_data) != 0 || !f.name)
            return 0;
        for (int i = 0; i < NUM_SLAVES; ++i) {
            peer_t *candidate = &peers[i];
            if (candidate->state != DISCONNECTED) continue;
            size_t n = strlen(candidate->name);
            if (f.name_len != n || memcmp(f.name, candidate->name, n) != 0) continue;
            candidate->state = CONNECTING;
            int rc = ble_gap_disc_cancel();
            if (rc != 0) {
                reset_peer(candidate);
                ESP_LOGW(TAG, "Stop scan failed, rc=%d", rc);
                return 0;
            }
            ESP_LOGI(TAG, "Found %s. Connecting...", candidate->name);
            rc = ble_gap_connect(own_addr_type, &d->addr, 10000, NULL,
                                 gap_event, candidate);
            if (rc != 0) {
                ESP_LOGW(TAG, "Connection start failed for %s: %d", candidate->name, rc);
                reset_peer(candidate);
                start_scan();
            }
            break;
        }
        return 0;
    }
    case BLE_GAP_EVENT_CONNECT:
        if (!p) return 0;
        if (event->connect.status == 0) {
            p->conn = event->connect.conn_handle;
            p->state = DISCOVERING;
            ESP_LOGI(TAG, "Connected to %s, discovering service...", p->name);
            int rc = ble_gattc_disc_svc_by_uuid(p->conn, &SERVICE_UUID.u,
                                                  svc_discovered, p);
            if (rc != 0) ble_gap_terminate(p->conn, BLE_ERR_REM_USER_CONN_TERM);
        } else {
            ESP_LOGW(TAG, "%s failed to connect: %d", p->name, event->connect.status);
            reset_peer(p);
            start_scan();
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        for (int i = 0; i < NUM_SLAVES; ++i) {
            if (peers[i].conn == event->disconnect.conn.conn_handle) {
                ESP_LOGW(TAG, "%s disconnected. Reconnecting...", peers[i].name);
                reset_peer(&peers[i]);
                break;
            }
        }
        start_scan();
        return 0;
    case BLE_GAP_EVENT_DISC_COMPLETE:
        start_scan();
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
    ESP_LOGI(TAG, "MASTER BLE MAC: %02X:%02X:%02X:%02X:%02X:%02X",
             addr[5], addr[4], addr[3], addr[2], addr[1], addr[0]);
    start_scan();
}

static void nimble_host_task(void *param) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void button_task(void *param) {
    bool last = false;
    while (true) {
        bool pressed = (gpio_get_level(BUTTON_GPIO) == 0);
        if (pressed && !last) {
            vTaskDelay(pdMS_TO_TICKS(25));  // Debounce.
            if (gpio_get_level(BUTTON_GPIO) == 0) {
                led_on = !led_on;
                ESP_LOGI(TAG, "BUTTON -> LED %s", led_on ? "ON" : "OFF");
                for (int i = 0; i < NUM_SLAVES; ++i) send_state(&peers[i]);
            }
        }
        last = pressed;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void app_main(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    gpio_config_t cfg = { .pin_bit_mask = (1ULL << BUTTON_GPIO),
                          .mode = GPIO_MODE_INPUT,
                          .pull_up_en = GPIO_PULLUP_ENABLE,
                          .pull_down_en = GPIO_PULLDOWN_DISABLE,
                          .intr_type = GPIO_INTR_DISABLE };
    ESP_ERROR_CHECK(gpio_config(&cfg));
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    nimble_port_freertos_init(nimble_host_task);
    xTaskCreate(button_task, "button_task", 3072, NULL, 5, NULL);
    ESP_LOGI(TAG, "ESP32-S3 MASTER started. Button GPIO4 -> GND.");
}
