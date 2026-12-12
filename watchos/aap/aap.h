/*
 * aap.h - Portable C99 Apple Accessory Protocol (AAP) and BLE proximity parser.
 *
 * Pure C99, zero dynamic allocation, zero platform dependencies.
 * Designed for both the watchOS 2.2.2 (armv7k) AAP daemon and NanoEmu's
 * simulated AirPods peripheral.
 *
 * Protocol framing and model capability metadata reference n7airpods
 * (Copyright (c) 2026 Danilo Fragoso, MIT License) and public protocol
 * documentation. See NOTICE.md for full attributions and license text.
 */
#ifndef AAP_H
#define AAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Transport constants -------------------------------------------------- */

#define AAP_L2CAP_PSM            0x1001u
#define AAP_SDP_UUID             "74ec2172-0bad-4d01-8f77-997b2be0722a"

/* ---- Wire frame lengths --------------------------------------------------- */

#define AAP_HEADER_LEN           4u
#define AAP_MIN_FRAME_LEN        6u     /* 4-byte header + 2-byte LE16 opcode */
#define AAP_MAX_PACKET_LEN       1024u

#define AAP_HANDSHAKE_LEN        16u
#define AAP_SUBSCRIBE_LEN        10u
#define AAP_FEATURES_LEN         14u    /* 04 00 04 00 4D 00 [flags] 00*7     */
#define AAP_CONTROL_LEN          11u    /* strictly 11 bytes on the wire      */
#define AAP_KEY_REQ_LEN          8u

/* Default feature flags for opcode 0x004D */
#define AAP_FEATURES_DEFAULT     0xD7u  /* Adaptive + Conversational Awareness */
#define AAP_FEATURES_LEGACY      0xFFu  /* older macOS capture flags           */

/* ---- AAP opcodes (LE16 at byte offset 4..5) ------------------------------- */

#define AAP_OP_HANDSHAKE         0x0001u
#define AAP_OP_BATTERY           0x0004u
#define AAP_OP_EAR_DETECTION     0x0006u
#define AAP_OP_CONTROL           0x0009u
#define AAP_OP_SUBSCRIBE         0x000Fu
#define AAP_OP_DEVICE_INFO       0x001Du
#define AAP_OP_REQUEST_KEYS      0x0030u
#define AAP_OP_PROXIMITY_KEYS    0x0031u
#define AAP_OP_CA_SPEAKING       0x004Bu
#define AAP_OP_FEATURES          0x004Du

/* ---- Control command identifiers (opcode 0x0009, byte offset 6) ----------- */

#define AAP_CTL_EAR_DETECTION        0x0Au /* 0x01 enabled, 0x02 disabled     */
#define AAP_CTL_LISTENING_MODE       0x0Du /* 0x01..0x04                      */
#define AAP_CTL_PRESS_HOLD           0x16u /* v1 right bud, v2 left bud       */
#define AAP_CTL_LISTENING_MODE_CFGS  0x1Au /* bitmask of cycleable modes      */
#define AAP_CTL_ONE_BUD_ANC          0x1Bu /* 0x01 enabled, 0x02 disabled     */
#define AAP_CTL_CHIME_VOLUME         0x1Fu /* 0..100                          */
#define AAP_CTL_CONV_AWARENESS       0x28u /* 0x01 on, 0x02 off               */
#define AAP_CTL_AUTO_ANC_STRENGTH    0x2Eu /* 0..100                          */
#define AAP_CTL_IN_CASE_TONE         0x31u /* 0x01 on, 0x02 off               */

/* Listening mode cycle bitmask bits (for AAP_CTL_LISTENING_MODE_CFGS 0x1A) */
#define AAP_MODE_MASK_OFF            0x01u
#define AAP_MODE_MASK_ANC            0x02u
#define AAP_MODE_MASK_TRANSPARENCY   0x04u
#define AAP_MODE_MASK_ADAPTIVE       0x08u
#define AAP_MODE_MASK_ALL            0x0Fu

/* Proximity key types (opcode 0x0030 / 0x0031) */
#define AAP_KEY_TYPE_IRK             0x01u
#define AAP_KEY_TYPE_ENC             0x04u

/* ---- Error codes ---------------------------------------------------------- */

typedef enum {
    AAP_OK                =  0,
    AAP_ERR_INVALID_ARG   = -1,
    AAP_ERR_BUF_TOO_SMALL = -2,
    AAP_ERR_TRUNCATED     = -3,
    AAP_ERR_BAD_HEADER    = -4,
    AAP_ERR_MALFORMED     = -5,
    AAP_ERR_UNPAIRED      = -6,
    AAP_ERR_NOT_AIRPODS   = -7,
    AAP_ERR_KEY_MISMATCH  = -8
} aap_err_t;

/* ---- Listening modes ------------------------------------------------------ */

typedef enum {
    AAP_MODE_OFF          = 1,
    AAP_MODE_ANC          = 2,
    AAP_MODE_TRANSPARENCY = 3,
    AAP_MODE_ADAPTIVE     = 4
} aap_listening_mode_t;

/* ---- Battery component & status (opcode 0x0004) --------------------------- */

typedef enum {
    AAP_BATT_COMP_SINGLE = 0x01,
    AAP_BATT_COMP_RIGHT  = 0x02,
    AAP_BATT_COMP_LEFT   = 0x04,
    AAP_BATT_COMP_CASE   = 0x08
} aap_battery_component_t;

typedef enum {
    AAP_BATT_STATUS_UNKNOWN      = 0x00,
    AAP_BATT_STATUS_CHARGING     = 0x01,
    AAP_BATT_STATUS_DISCHARGING  = 0x02,
    AAP_BATT_STATUS_DISCONNECTED = 0x04
} aap_battery_status_t;

#define AAP_MAX_BATTERY_ENTRIES 8u

typedef struct {
    uint8_t component;   /* aap_battery_component_t (raw wire value)          */
    int8_t  level;       /* 0..100, or -1 if disconnected / unknown           */
    uint8_t raw_level;   /* raw level byte from the wire                      */
    uint8_t status;      /* aap_battery_status_t (raw wire value)             */
} aap_battery_entry_t;

typedef struct {
    uint8_t             count;
    aap_battery_entry_t entries[AAP_MAX_BATTERY_ENTRIES];
} aap_battery_event_t;

/* ---- Ear detection (opcode 0x0006) ---------------------------------------- */

typedef enum {
    AAP_EAR_IN_EAR       = 0x00,
    AAP_EAR_OUT_OF_EAR   = 0x01,
    AAP_EAR_IN_CASE      = 0x02,
    AAP_EAR_DISCONNECTED = 0x03
} aap_ear_state_t;

typedef struct {
    uint8_t primary;     /* aap_ear_state_t */
    uint8_t secondary;   /* aap_ear_state_t */
} aap_ear_event_t;

/* ---- Control / listening mode / conversational awareness ------------------ */

typedef struct {
    aap_listening_mode_t mode;
} aap_listening_mode_event_t;

typedef struct {
    bool enabled;
} aap_conv_awareness_event_t;

typedef enum {
    AAP_CA_LEVEL_SPEAKING_LOW = 0x01,
    AAP_CA_LEVEL_SPEAKING     = 0x02,
    AAP_CA_LEVEL_RESTORE      = 0x03
} aap_ca_speaking_level_t;

typedef struct {
    uint8_t level;         /* 0x01/0x02 reduce volume, 0x03 restore           */
    bool    reduce_volume; /* true when level is 0x01 or 0x02                 */
} aap_ca_speaking_event_t;

typedef struct {
    uint8_t id;
    uint8_t data[4];
} aap_control_event_t;

/* ---- Device information (opcode 0x001D) ----------------------------------- */

typedef struct {
    char    name[64];
    char    model_number[16];     /* e.g. "A3048"                             */
    char    manufacturer[32];     /* e.g. "Apple Inc."                        */
    char    serial_number[24];
    char    firmware_version[24];
    char    serial_left[24];
    char    serial_right[24];
    uint8_t field_count;
} aap_device_info_t;

/* ---- Proximity keys (opcode 0x0031) --------------------------------------- */

typedef struct {
    uint8_t count;
    bool    has_enc_key;
    uint8_t enc_key[16];
    bool    has_irk;
    uint8_t irk[16];
} aap_keys_event_t;

/* ---- Host-originated decoded events (for simulator / round-trip) ---------- */

typedef struct {
    uint32_t mask;
} aap_subscribe_event_t;

typedef struct {
    uint8_t flags;
} aap_features_event_t;

typedef struct {
    uint16_t key_type;
} aap_key_request_event_t;

typedef struct {
    /* Non-owning view into the caller's input buffer passed to aap_decode(). */
    const uint8_t *payload;
    size_t         payload_len;
} aap_unknown_event_t;

/* ---- Tagged event union --------------------------------------------------- */

typedef enum {
    AAP_EVENT_UNKNOWN = 0,
    AAP_EVENT_BATTERY,
    AAP_EVENT_EAR_DETECTION,
    AAP_EVENT_LISTENING_MODE,
    AAP_EVENT_CONV_AWARENESS,
    AAP_EVENT_CONV_AWARENESS_SPEAKING,
    AAP_EVENT_CONTROL,
    AAP_EVENT_DEVICE_INFO,
    AAP_EVENT_PROXIMITY_KEYS,
    AAP_EVENT_HANDSHAKE,
    AAP_EVENT_SUBSCRIBE,
    AAP_EVENT_FEATURES,
    AAP_EVENT_KEY_REQUEST
} aap_event_type_t;

typedef struct {
    aap_event_type_t type;
    uint16_t         opcode;
    union {
        aap_battery_event_t        battery;
        aap_ear_event_t            ear;
        aap_listening_mode_event_t listening_mode;
        aap_conv_awareness_event_t conv_awareness;
        aap_ca_speaking_event_t    ca_speaking;
        aap_control_event_t        control;
        aap_device_info_t          device_info;
        aap_keys_event_t           keys;
        aap_subscribe_event_t      subscribe;
        aap_features_event_t       features;
        aap_key_request_event_t    key_request;
        aap_unknown_event_t        unknown;
    } u;
} aap_event_t;

/* ---- Encoders (return bytes written >= 0, or negative aap_err_t) ---------- */

int aap_encode_handshake(uint8_t *buf, size_t cap);
int aap_encode_subscribe(uint8_t *buf, size_t cap);
int aap_encode_subscribe_mask(uint8_t *buf, size_t cap, uint32_t mask);
int aap_encode_feature_enable(uint8_t *buf, size_t cap, uint8_t flags);

/* Fixed 11-byte control command frame (opcode 0x0009). */
int aap_encode_control(uint8_t *buf, size_t cap, uint8_t id,
                       uint8_t v1, uint8_t v2, uint8_t v3, uint8_t v4);

int aap_encode_listening_mode(uint8_t *buf, size_t cap, aap_listening_mode_t mode);
int aap_encode_listening_mode_configs(uint8_t *buf, size_t cap, uint8_t mask);
int aap_encode_one_bud_anc(uint8_t *buf, size_t cap, bool enabled);
int aap_encode_chime_volume(uint8_t *buf, size_t cap, uint8_t volume);
int aap_encode_ear_detection(uint8_t *buf, size_t cap, bool enabled);
int aap_encode_conv_awareness(uint8_t *buf, size_t cap, bool enabled);
int aap_encode_auto_anc_strength(uint8_t *buf, size_t cap, uint8_t strength);

int aap_encode_request_keys(uint8_t *buf, size_t cap, uint8_t key_type);

/* ---- Decoder (return AAP_OK or negative aap_err_t) ------------------------ */

int aap_decode(const uint8_t *data, size_t len, aap_event_t *out);

/* ---- BLE proximity pairing advertisement (4C 00 07 19 ...) ---------------- */

#define AAP_BLE_ADV_MIN_LEN      29u

#define AAP_BLE_FLAG_CHG_L       (1u << 0)
#define AAP_BLE_FLAG_CHG_R       (1u << 1)
#define AAP_BLE_FLAG_CHG_C       (1u << 2)
#define AAP_BLE_FLAG_LID_OPEN    (1u << 3)
#define AAP_BLE_FLAG_EAR_L       (1u << 4)
#define AAP_BLE_FLAG_EAR_R       (1u << 5)
#define AAP_BLE_FLAG_ONE_IN_CASE (1u << 6)
#define AAP_BLE_FLAG_BOTH_IN_CASE (1u << 7)
#define AAP_BLE_FLAG_EXACT       (1u << 8)  /* 1% decrypted battery levels    */
#define AAP_BLE_FLAG_VERIFIED    (1u << 9)  /* identity verified with ENC_KEY */

typedef struct {
    uint16_t model_id;      /* big-endian BLE model id, e.g. 0x2420           */
    int8_t   left_pct;      /* 0..100, or -1 if unknown                       */
    int8_t   right_pct;     /* 0..100, or -1 if unknown                       */
    int8_t   case_pct;      /* 0..100, or -1 if unknown                       */
    uint32_t flags;         /* AAP_BLE_FLAG_* bitmask                         */
    uint8_t  status_raw;    /* byte [7]                                       */
    uint8_t  lid_raw;       /* byte [10]                                      */
    uint8_t  color;         /* byte [11]                                      */
    uint8_t  conn_state;    /* byte [12]                                      */
    bool     primary_left;  /* true if left pod is primary in this advert     */
} aap_ble_adv_t;

/* Returns true if model_id is a known AirPods BLE id or follows the 0xXX20 rule. */
bool aap_ble_is_airpods_model(uint16_t model_id);

/*
 * Parse an Apple proximity pairing BLE advertisement (raw manufacturer data
 * starting with 4C 00 07 19, or a full AD payload containing that signature).
 *
 * If enc_key != NULL, decrypts bytes [13..28] with AES-128-ECB, checks
 * plausibility and consistency against the unencrypted 10% nibbles, and
 * populates 1% levels + AAP_BLE_FLAG_EXACT | AAP_BLE_FLAG_VERIFIED.
 * Returns AAP_ERR_KEY_MISMATCH if decryption fails consistency checks.
 */
int aap_ble_parse_adv(const uint8_t *data, size_t len,
                      const uint8_t enc_key[16], aap_ble_adv_t *out);

/*
 * Cross-check coarse BLE battery levels against live AAP battery readings when
 * no ENC_KEY is available (returns true if all known pairs agree within 15%).
 */
bool aap_ble_match_aap_battery(const aap_ble_adv_t *adv,
                               int8_t aap_left, int8_t aap_right);

/* ---- Model capability table ----------------------------------------------- */

#define AAP_FEAT_CASE         (1u << 0) /* charging case with own battery     */
#define AAP_FEAT_EAR_DETECT   (1u << 1) /* automatic ear detection            */
#define AAP_FEAT_PRESS_HOLD   (1u << 2) /* press-and-hold actions per bud     */
#define AAP_FEAT_NC_MODES     (1u << 3) /* Off / ANC / Transparency           */
#define AAP_FEAT_ADAPTIVE     (1u << 4) /* Adaptive Audio (mode 4)            */
#define AAP_FEAT_CONV_AWARE   (1u << 5) /* Conversational Awareness           */
#define AAP_FEAT_ONE_BUD_NC   (1u << 6) /* ANC with one AirPod                */
#define AAP_FEAT_CASE_TONE    (1u << 7) /* charging case sounds               */
#define AAP_FEAT_SINGLE_BATT  (1u << 8) /* single battery (AirPods Max)       */

typedef struct {
    uint16_t    ble_id;        /* BLE proximity model id, 0 for unknown       */
    const char *name;          /* marketing name                              */
    const char *model_numbers; /* comma-delimited A-numbers, e.g. ",A3048,"   */
    uint32_t    features;      /* AAP_FEAT_* bitmask                          */
} aap_model_info_t;

/*
 * Look up model capabilities in priority order:
 *   1. ble_id (if non-zero)
 *   2. model_number (exact A-number match, e.g. "A3048")
 *   3. name (case-insensitive substring heuristic)
 *   4. conservative fallback ("AirPods", BASIC features)
 * Never returns NULL.
 */
const aap_model_info_t *aap_model_find(uint16_t ble_id,
                                       const char *model_number,
                                       const char *name);

/* True if the model supports switching to the given listening mode. */
bool aap_model_supports_mode(const aap_model_info_t *model,
                             aap_listening_mode_t mode);

/* Bitmask of listening modes supported by this model (for control id 0x1A). */
uint8_t aap_model_allowed_mode_mask(const aap_model_info_t *model);

#ifdef __cplusplus
}
#endif

#endif /* AAP_H */
