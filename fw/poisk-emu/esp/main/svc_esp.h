/* Poisk-1 ESP port: INT E0h services backend (docs/services.md) for the
 * Waveshare ESP32-S3-Touch-LCD-2.8B ("Poisk-0" bench board).
 *
 * RTC: PCF85063 (I2C 0x51) + SNTP; power: VBAT on GPIO4 (ADC1); backlight:
 * the board's LEDC PWM; Wi-Fi STA, TCP/TLS (esp-tls) and HTTP(S) GET
 * (esp_http_client).
 *
 * Threading: the backend functions run on core 1 inside the emulator task
 * (the E3h port write). They only touch memory: snapshots under a spinlock,
 * single-producer/single-consumer rings, and non-blocking queue sends.
 * All driver and network work runs in core-0 tasks ("svc_net" plus three
 * "svc_job" workers for DNS / connect / TLS handshake / HTTP transfers). */
#ifndef POISK_SVC_ESP_H
#define POISK_SVC_ESP_H

#include <stddef.h>
#include "svc.h"
#include "poisk_esp.h"

/* Core 0, after board_early_init() and before place_low_ram(): reads the
 * RTC, sets the time zone, starts the ADC, NVS, Wi-Fi (if ini->wifi) and
 * the service tasks. Never fails hard: a missing part drops its caps bit. */
void              svc_esp_start(const PoiskIni *ini);
const SvcBackend *svc_esp_backend(void);
/* Extra internal RAM to leave free for the network stack (0 without Wi-Fi). */
size_t            svc_esp_int_reserve(void);
/* "wifi=up,rssi=-55,ip=192.168.1.5,conns=1,rtc=ok" for the 5 s log line. */
void              svc_esp_status(char *buf, size_t n);

#endif
