/* Poisk-1 ESP port: USB HID keyboard, boot protocol, straight on usb_host.
 * The IDF HID host class driver (espressif/usb_host_hid) is a managed
 * component and is not in the offline IDF tree, so this is the raw path:
 * find the first interface with class 3 / subclass 1 / protocol 1, claim it,
 * SET_PROTOCOL(boot), SET_IDLE(0), then keep one interrupt-IN transfer queued
 * and diff the 8-byte boot reports into key-down / key-up events.
 * One keyboard at a time, no hubs (the S3 host has no hub support in IDF 5.2).
 * Runs on core 0. */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_intr_alloc.h"
#include "usb/usb_host.h"
#include "poisk_esp.h"

static const char *TAG = "usbkbd";

static usb_kbd_cb_t kbd_cb;
static usb_host_client_handle_t client;
static volatile uint8_t new_addr;            /* 0 = none */
static volatile bool dev_gone;
static volatile int connected;

typedef struct {
    usb_device_handle_t dev;
    uint8_t  ifnum, ep, mps;
    usb_transfer_t *in;
    usb_transfer_t *ctl;
    volatile bool ctl_done;
    volatile bool in_busy;
    uint8_t  prev[8];
} Kbd;
static Kbd kb;

int usb_kbd_connected(void) { return connected; }

static void client_cb(const usb_host_client_event_msg_t *msg, void *arg)
{
    if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) new_addr = msg->new_dev.address;
    else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE && msg->dev_gone.dev_hdl == kb.dev) dev_gone = true;
}

static void lib_task(void *arg)
{
    for (;;) {
        uint32_t flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
        if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) usb_host_device_free_all();
    }
}

static int has_key(const uint8_t *r, uint8_t k)
{
    for (int i = 2; i < 8; i++) if (r[i] == k) return 1;
    return 0;
}

static void report(const uint8_t *r)
{
    if (r[2] == 0x01) return;                /* ErrorRollOver: keep the old state */
    uint8_t chg = r[0] ^ kb.prev[0];
    for (int b = 0; b < 8; b++)
        if (chg & (1u << b)) kbd_cb((uint8_t)(0xE0 + b), (r[0] >> b) & 1);
    for (int i = 2; i < 8; i++)
        if (kb.prev[i] > 3 && !has_key(r, kb.prev[i])) kbd_cb(kb.prev[i], 0);
    for (int i = 2; i < 8; i++)
        if (r[i] > 3 && !has_key(kb.prev, r[i])) kbd_cb(r[i], 1);
    memcpy(kb.prev, r, 8);
}

static void in_cb(usb_transfer_t *t)
{
    if (t->status == USB_TRANSFER_STATUS_COMPLETED && t->actual_num_bytes >= 8)
        report(t->data_buffer);
    if (t->status == USB_TRANSFER_STATUS_NO_DEVICE || t->status == USB_TRANSFER_STATUS_CANCELED || dev_gone) {
        kb.in_busy = false;
        return;
    }
    if (usb_host_transfer_submit(t) != ESP_OK) kb.in_busy = false;
}

static void ctl_cb(usb_transfer_t *t) { kb.ctl_done = true; }

/* Class request to the interface, no data stage. */
static esp_err_t hid_set(uint8_t req, uint16_t value)
{
    usb_setup_packet_t *s = (usb_setup_packet_t *)kb.ctl->data_buffer;
    s->bmRequestType = USB_BM_REQUEST_TYPE_DIR_OUT | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE;
    s->bRequest = req;
    s->wValue = value;
    s->wIndex = kb.ifnum;
    s->wLength = 0;
    kb.ctl->num_bytes = sizeof(usb_setup_packet_t);
    kb.ctl->device_handle = kb.dev;
    kb.ctl->bEndpointAddress = 0;
    kb.ctl->callback = ctl_cb;
    kb.ctl_done = false;
    esp_err_t r = usb_host_transfer_submit_control(client, kb.ctl);
    if (r != ESP_OK) return r;
    for (int i = 0; i < 50 && !kb.ctl_done; i++) usb_host_client_handle_events(client, pdMS_TO_TICKS(10));
    if (!kb.ctl_done) return ESP_ERR_TIMEOUT;
    return kb.ctl->status == USB_TRANSFER_STATUS_COMPLETED ? ESP_OK : ESP_FAIL;
}

/* Walk the configuration descriptor for a boot keyboard interface + its IN endpoint. */
static int find_boot_kbd(const usb_config_desc_t *cfg)
{
    const uint8_t *p = (const uint8_t *)cfg, *end = p + cfg->wTotalLength;
    int in_kbd = 0;
    while (p + 2 <= end && p[0] >= 2) {
        if (p[1] == USB_B_DESCRIPTOR_TYPE_INTERFACE && p[0] >= 9) {
            in_kbd = (p[5] == 3 && p[6] == 1 && p[7] == 1);
            if (in_kbd) kb.ifnum = p[2];
        } else if (p[1] == USB_B_DESCRIPTOR_TYPE_ENDPOINT && p[0] >= 7 && in_kbd) {
            if ((p[2] & 0x80) && (p[3] & 3) == 3) {
                kb.ep = p[2];
                kb.mps = p[4] ? p[4] : 8;
                return 0;
            }
        }
        p += p[0];
    }
    return -1;
}

static void open_device(uint8_t addr)
{
    if (kb.dev) return;                      /* one keyboard only */
    if (usb_host_device_open(client, addr, &kb.dev) != ESP_OK) { kb.dev = NULL; return; }
    const usb_config_desc_t *cfg = NULL;
    if (usb_host_get_active_config_descriptor(kb.dev, &cfg) != ESP_OK || find_boot_kbd(cfg)) {
        ESP_LOGW(TAG, "device %u is not a boot keyboard", addr);
        usb_host_device_close(client, kb.dev);
        kb.dev = NULL;
        return;
    }
    if (usb_host_interface_claim(client, kb.dev, kb.ifnum, 0) != ESP_OK) {
        ESP_LOGW(TAG, "claim interface %u failed", kb.ifnum);
        usb_host_device_close(client, kb.dev);
        kb.dev = NULL;
        return;
    }
    if (hid_set(0x0B, 0) != ESP_OK) ESP_LOGW(TAG, "SET_PROTOCOL(boot) failed");   /* boot protocol */
    if (hid_set(0x0A, 0) != ESP_OK) ESP_LOGW(TAG, "SET_IDLE failed");              /* report on change only */
    memset(kb.prev, 0, sizeof kb.prev);
    kb.in->device_handle = kb.dev;
    kb.in->bEndpointAddress = kb.ep;
    kb.in->num_bytes = kb.mps;
    kb.in->callback = in_cb;
    kb.in_busy = true;
    if (usb_host_transfer_submit(kb.in) != ESP_OK) {
        kb.in_busy = false;
        ESP_LOGW(TAG, "interrupt IN submit failed");
    }
    connected = 1;
    ESP_LOGI(TAG, "keyboard at address %u, interface %u, EP 0x%02x, MPS %u", addr, kb.ifnum, kb.ep, kb.mps);
}

static void close_device(void)
{
    if (!kb.dev) return;
    usb_host_endpoint_halt(kb.dev, kb.ep);
    usb_host_endpoint_flush(kb.dev, kb.ep);
    usb_host_endpoint_clear(kb.dev, kb.ep);
    for (int i = 0; i < 20 && kb.in_busy; i++) usb_host_client_handle_events(client, pdMS_TO_TICKS(5));
    usb_host_interface_release(client, kb.dev, kb.ifnum);
    usb_host_device_close(client, kb.dev);
    kb.dev = NULL;
    connected = 0;
    /* release every key the keyboard held */
    static const uint8_t zero[8];
    report(zero);
    ESP_LOGI(TAG, "keyboard removed");
}

static void client_task(void *arg)
{
    usb_host_client_config_t cc = {
        .is_synchronous = false,
        .max_num_event_msg = 5,
        .async = { .client_event_callback = client_cb, .callback_arg = NULL },
    };
    ESP_ERROR_CHECK(usb_host_client_register(&cc, &client));
    ESP_ERROR_CHECK(usb_host_transfer_alloc(64, 0, &kb.in));
    ESP_ERROR_CHECK(usb_host_transfer_alloc(sizeof(usb_setup_packet_t) + 64, 0, &kb.ctl));
    for (;;) {
        usb_host_client_handle_events(client, pdMS_TO_TICKS(50));
        if (new_addr) {
            uint8_t a = new_addr;
            new_addr = 0;
            open_device(a);
        }
        if (dev_gone) {
            close_device();
            dev_gone = false;
        }
    }
}

void usb_kbd_start(usb_kbd_cb_t cb)
{
    kbd_cb = cb;
    usb_host_config_t hc = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    esp_err_t r = usb_host_install(&hc);
    if (r != ESP_OK) {
        ESP_LOGE(TAG, "usb_host_install: %s", esp_err_to_name(r));
        return;
    }
    xTaskCreatePinnedToCore(lib_task, "usb_lib", 3072, NULL, 6, NULL, 0);
    xTaskCreatePinnedToCore(client_task, "usb_kbd", 4096, NULL, 5, NULL, 0);
    ESP_LOGI(TAG, "USB host started (boot-protocol keyboard)");
}
