/* Poisk-1 emulator: INT E0h services v1.1 (docs/services.md, section 7).
 *
 * The extension ROM at E4000h (sw/svc/svcrom.asm, embedded as svcrom.h)
 * pushes a 20-byte register block and writes its address to ports E0h-E3h:
 *   E0h/E1h = offset (word), E2h/E3h = segment (word).
 * The write to E3h runs the call synchronously: the block is read from guest
 * memory, the function (AH) runs, the outputs and CF go back into the block.
 * A read of E0h returns 53h ('S'). E4h-E7h are reserved (read FFh).
 *
 * Block layout (word offsets): 0 FLAGS, 2 AX, 4 BX, 6 CX, 8 DX, 10 BP,
 * 12 SI, 14 DI, 16 DS, 18 ES.
 *
 * Platform work goes through SvcBackend (function pointers). A NULL backend
 * (or a NULL function) answers: 00h with caps 0, RTC NOTREADY, network
 * NONET, handle functions NOHANDLE, the rest NOFUNC. The core validates every
 * guest length, string and handle before a backend sees it.
 */
#ifndef POISK_SVC_H
#define POISK_SVC_H

#include "platform.h"

#define SVC_PORT_BASE 0xE0u     /* E0h-E7h */
#define SVC_PORT_LAST 0xE7u
#define SVC_ID        0x53u     /* read of E0h ('S') */
#define SVC_ROM_BASE  0xE4000u  /* extension ROM, 2 KB */
#define SVC_ROM_SIZE  0x800u

#define SVC_MAGIC     0x5053u   /* AX from 00h ('PS') */
#define SVC_VERSION   0x0101u   /* 1.1 */
#define SVC_HANDLES   8         /* connection handles 1..8 */

/* Functions (AH) */
enum {
    SVC_F_INFO = 0x00, SVC_F_RTC = 0x01, SVC_F_POWER = 0x02, SVC_F_BACKLIGHT = 0x03,
    SVC_F_WIFI_STATE = 0x10, SVC_F_WIFI_SCAN = 0x11, SVC_F_WIFI_JOIN = 0x12, SVC_F_WIFI_OFF = 0x13,
    SVC_F_OPEN = 0x20, SVC_F_SEND = 0x21, SVC_F_RECV = 0x22, SVC_F_STATUS = 0x23,
    SVC_F_CLOSE = 0x24, SVC_F_HTTP_GET = 0x28, SVC_F_HTTP_INFO = 0x29,
    SVC_F_SSH_OPEN = 0x2A, SVC_F_SSH_KEY = 0x2B, SVC_F_AGENT_INFO = 0x2C, SVC_F_AGENT_ASK = 0x2D
};

/* Capability bits (CX from 00h) */
#define SVC_CAP_RTC   0x0001u
#define SVC_CAP_POWER 0x0002u
#define SVC_CAP_WIFI  0x0004u
#define SVC_CAP_TCP   0x0008u
#define SVC_CAP_TLS   0x0010u
#define SVC_CAP_HTTP  0x0020u
#define SVC_CAP_SSH   0x0040u
#define SVC_CAP_AGENT 0x0080u

/* Platforms (DX from 00h) */
#define SVC_PLAT_NONE  0        /* no backend */
#define SVC_PLAT_EMU   1        /* emulator on a PC */
#define SVC_PLAT_P0    2        /* Poisk-0 (ESP32-S3) */
#define SVC_PLAT_N1    3

/* Open flags (AL of 20h) */
#define SVC_OPEN_TLS          0x01
#define SVC_OPEN_TLS_NOVERIFY 0x02

/* Error codes (AL when CF = 1). SVC_OK = 0 is success for backend calls. */
enum {
    SVC_OK = 0, SVC_E_NOFUNC = 0x01, SVC_E_NOTREADY = 0x02, SVC_E_BUSY = 0x03,
    SVC_E_BADARG = 0x04, SVC_E_NOHANDLE = 0x05, SVC_E_NONET = 0x06, SVC_E_DNS = 0x07,
    SVC_E_REFUSED = 0x08, SVC_E_TLS = 0x09, SVC_E_CLOSED = 0x0A, SVC_E_TOOLONG = 0x0B,
    SVC_E_NOMEM = 0x0C, SVC_E_AUTH = 0x0D, SVC_E_HOSTKEY = 0x0E, SVC_E_NOCONF = 0x0F
};

/* Connection states (AL from 23h) */
enum { SVC_ST_CLOSED = 0, SVC_ST_CONNECT = 1, SVC_ST_OPEN = 2, SVC_ST_EOF = 3, SVC_ST_ERROR = 4,
       SVC_ST_HOSTKEY = 5 /* SSH: the server key must be confirmed (2Bh) */ };
/* Wi-Fi states (AL from 10h) */
enum { SVC_WF_OFF = 0, SVC_WF_IDLE = 1, SVC_WF_JOINING = 2, SVC_WF_UP = 3, SVC_WF_FAIL = 4 };

/* Limits of guest strings, NUL excluded. Longer = TOOLONG. */
#define SVC_HOST_MAX  255
#define SVC_URL_MAX   255
#define SVC_SSID_MAX  32
#define SVC_PASS_MAX  64
#define SVC_USER_MAX  63
#define SVC_SSHPASS_MAX 127
#define SVC_INFO_SIZE 64        /* key fingerprint / agent name, NUL included */
#define SVC_ASK_MAX   4096      /* bytes of one question */

/* Server key status (AL from 2Bh, AL=0) and decisions */
enum { SVC_KEY_KNOWN = 0, SVC_KEY_NEW = 1, SVC_KEY_CHANGED = 2 };
enum { SVC_KEYOP_READ = 0, SVC_KEYOP_ACCEPT = 1, SVC_KEYOP_REJECT = 2 };

typedef struct SvcTime {
    uint16_t year;
    uint8_t  month, day, hour, minute, second;
} SvcTime;

typedef struct SvcPower {
    uint8_t  percent;           /* 0-100, FFh = unknown (no battery) */
    uint8_t  flags;             /* bit0 charging, bit1 external power */
    uint16_t mv;                /* battery voltage, 0 = unknown */
} SvcPower;

typedef struct SvcWifiState {
    uint8_t  state;             /* SVC_WF_* */
    uint8_t  bars;              /* 0-4 */
    int8_t   rssi;              /* dBm */
    uint8_t  ip[4];             /* ip[0].ip[1].ip[2].ip[3] */
    char     ssid[SVC_SSID_MAX + 1];
} SvcWifiState;

typedef struct SvcWifiAp {      /* 36 bytes in guest memory */
    char     ssid[SVC_SSID_MAX + 1];
    int8_t   rssi;
    uint8_t  security;          /* 0 open, 1 WEP, 2 WPA, 3 WPA2/3 */
    uint8_t  channel;
} SvcWifiAp;
#define SVC_AP_SIZE   36
#define SVC_SCAN_MAX  16        /* entries passed to the backend per read */

typedef struct SvcConnStatus {
    uint8_t  state;             /* SVC_ST_* */
    uint32_t avail;             /* bytes waiting to be read (clamped to FFFFh) */
    uint16_t http_code;         /* 28h connections, else 0 */
} SvcConnStatus;

/* Every function returns SVC_OK or an SVC_E_* code. A NULL pointer means
 * "not supported" (see the header comment). Strings are NUL-terminated and
 * length-checked; handles are 1..SVC_HANDLES; buffers are host memory. */
typedef struct SvcBackend {
    void     *ctx;
    uint16_t  platform;         /* SVC_PLAT_* */
    uint16_t  caps;             /* SVC_CAP_* bits */
    int (*rtc)(void *ctx, SvcTime *t);
    int (*power)(void *ctx, SvcPower *p);
    int (*backlight)(void *ctx, int set, uint8_t *level); /* set=0 read into *level */
    int (*wifi_state)(void *ctx, SvcWifiState *s);
    int (*wifi_scan_start)(void *ctx);
    int (*wifi_scan_read)(void *ctx, SvcWifiAp *ap, int max, int *n);
    int (*wifi_join)(void *ctx, const char *ssid, const char *pass);
    int (*wifi_off)(void *ctx);
    int (*conn_open)(void *ctx, const char *host, uint16_t port, uint8_t flags, int *handle);
    int (*conn_send)(void *ctx, int h, const uint8_t *buf, uint16_t len, uint16_t *sent);
    int (*conn_recv)(void *ctx, int h, uint8_t *buf, uint16_t len, uint16_t *got);
    int (*conn_status)(void *ctx, int h, SvcConnStatus *st);
    int (*conn_close)(void *ctx, int h);
    int (*http_get)(void *ctx, const char *url, int *handle);
    int (*http_info)(void *ctx, int h, uint16_t *code, uint32_t *len); /* len FFFFFFFFh = unknown */
    /* v1.1. pass "" = log in with the coprocessor's own key */
    int (*ssh_open)(void *ctx, const char *host, uint16_t port, const char *user,
                    const char *pass, uint8_t cols, uint8_t rows, int *handle);
    /* op SVC_KEYOP_*; READ fills fp[SVC_INFO_SIZE] and *status (SVC_KEY_*) */
    int (*ssh_key)(void *ctx, int h, int op, char *fp, uint8_t *status);
    int (*agent_info)(void *ctx, char *name, uint8_t *ready);   /* name[SVC_INFO_SIZE] */
    int (*agent_ask)(void *ctx, const uint8_t *text, uint16_t len, int fresh, int *handle); /* CP866 */
} SvcBackend;

/* Guest memory access used by the services (side-effect free). */
typedef struct SvcMem {
    void    *ctx;
    uint8_t (*rd)(void *ctx, uint32_t addr);              /* addr already 20-bit */
    void    (*wr)(void *ctx, uint32_t addr, uint8_t v);
} SvcMem;

typedef struct Svc {
    uint8_t  enabled;           /* 0 = ports absent (real Poisk-1) */
    uint8_t  latch[4];          /* E0h-E3h */
    const SvcBackend *be;
    SvcMem   mem;
    uint32_t calls;             /* statistics */
} Svc;

void    svc_init(Svc *s, int enabled, const SvcMem *mem);
void    svc_set_backend(Svc *s, const SvcBackend *be);
/* Port access; returns 1 if the port is a services port (and enabled). */
int     svc_in(Svc *s, uint16_t port, uint8_t *v);
int     svc_out(Svc *s, uint16_t port, uint8_t v);
/* Run one call on the block at seg:off (what the E3h write does). */
void    svc_call(Svc *s, uint16_t seg, uint16_t off);

#endif
