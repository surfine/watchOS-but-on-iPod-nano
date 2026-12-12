/*
 * aap.c - Portable C99 AAP encoder, L2CAP payload decoder, and model table.
 *
 * Protocol framing and model capability metadata adapted from n7airpods
 * (integration/aap_transport.c, app/aap_ctl/aap_models.c):
 *   Copyright (c) 2026 Danilo Fragoso
 *   MIT License (see NOTICE.md).
 */
#include "aap.h"

#include <string.h>

static uint16_t read_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static void write_hdr_op(uint8_t *buf, uint16_t opcode)
{
    buf[0] = 0x04u;
    buf[1] = 0x00u;
    buf[2] = 0x04u;
    buf[3] = 0x00u;
    buf[4] = (uint8_t)(opcode & 0xFFu);
    buf[5] = (uint8_t)((opcode >> 8) & 0xFFu);
}

/* ---- Encoders ------------------------------------------------------------- */

int aap_encode_handshake(uint8_t *buf, size_t cap)
{
    static const uint8_t k_handshake[AAP_HANDSHAKE_LEN] = {
        0x00u, 0x00u, 0x04u, 0x00u,
        0x01u, 0x00u, 0x02u, 0x00u,
        0x00u, 0x00u, 0x00u, 0x00u,
        0x00u, 0x00u, 0x00u, 0x00u
    };
    if (buf == NULL) {
        return AAP_ERR_INVALID_ARG;
    }
    if (cap < AAP_HANDSHAKE_LEN) {
        return AAP_ERR_BUF_TOO_SMALL;
    }
    memcpy(buf, k_handshake, AAP_HANDSHAKE_LEN);
    return (int)AAP_HANDSHAKE_LEN;
}

int aap_encode_subscribe_mask(uint8_t *buf, size_t cap, uint32_t mask)
{
    if (buf == NULL) {
        return AAP_ERR_INVALID_ARG;
    }
    if (cap < AAP_SUBSCRIBE_LEN) {
        return AAP_ERR_BUF_TOO_SMALL;
    }
    write_hdr_op(buf, AAP_OP_SUBSCRIBE);
    buf[6] = (uint8_t)(mask & 0xFFu);
    buf[7] = (uint8_t)((mask >> 8) & 0xFFu);
    buf[8] = (uint8_t)((mask >> 16) & 0xFFu);
    buf[9] = (uint8_t)((mask >> 24) & 0xFFu);
    return (int)AAP_SUBSCRIBE_LEN;
}

int aap_encode_subscribe(uint8_t *buf, size_t cap)
{
    return aap_encode_subscribe_mask(buf, cap, 0xFFFFFFFFu);
}

int aap_encode_feature_enable(uint8_t *buf, size_t cap, uint8_t flags)
{
    if (buf == NULL) {
        return AAP_ERR_INVALID_ARG;
    }
    if (cap < AAP_FEATURES_LEN) {
        return AAP_ERR_BUF_TOO_SMALL;
    }
    write_hdr_op(buf, AAP_OP_FEATURES);
    buf[6] = flags;
    for (size_t i = 7u; i < AAP_FEATURES_LEN; i++) {
        buf[i] = 0x00u;
    }
    return (int)AAP_FEATURES_LEN;
}

int aap_encode_control(uint8_t *buf, size_t cap, uint8_t id,
                       uint8_t v1, uint8_t v2, uint8_t v3, uint8_t v4)
{
    if (buf == NULL || id == 0u) {
        return AAP_ERR_INVALID_ARG;
    }
    if (cap < AAP_CONTROL_LEN) {
        return AAP_ERR_BUF_TOO_SMALL;
    }
    write_hdr_op(buf, AAP_OP_CONTROL);
    buf[6]  = id;
    buf[7]  = v1;
    buf[8]  = v2;
    buf[9]  = v3;
    buf[10] = v4;
    return (int)AAP_CONTROL_LEN;
}

int aap_encode_listening_mode(uint8_t *buf, size_t cap, aap_listening_mode_t mode)
{
    if (mode < AAP_MODE_OFF || mode > AAP_MODE_ADAPTIVE) {
        return AAP_ERR_INVALID_ARG;
    }
    return aap_encode_control(buf, cap, AAP_CTL_LISTENING_MODE, (uint8_t)mode, 0u, 0u, 0u);
}

int aap_encode_listening_mode_configs(uint8_t *buf, size_t cap, uint8_t mask)
{
    if (mask == 0u || (mask & (uint8_t)(~AAP_MODE_MASK_ALL)) != 0u) {
        return AAP_ERR_INVALID_ARG;
    }
    return aap_encode_control(buf, cap, AAP_CTL_LISTENING_MODE_CFGS, mask, 0u, 0u, 0u);
}

int aap_encode_one_bud_anc(uint8_t *buf, size_t cap, bool enabled)
{
    return aap_encode_control(buf, cap, AAP_CTL_ONE_BUD_ANC, enabled ? 0x01u : 0x02u, 0u, 0u, 0u);
}

int aap_encode_chime_volume(uint8_t *buf, size_t cap, uint8_t volume)
{
    if (volume > 100u) {
        return AAP_ERR_INVALID_ARG;
    }
    return aap_encode_control(buf, cap, AAP_CTL_CHIME_VOLUME, volume, 0u, 0u, 0u);
}

int aap_encode_ear_detection(uint8_t *buf, size_t cap, bool enabled)
{
    return aap_encode_control(buf, cap, AAP_CTL_EAR_DETECTION, enabled ? 0x01u : 0x02u, 0u, 0u, 0u);
}

int aap_encode_conv_awareness(uint8_t *buf, size_t cap, bool enabled)
{
    return aap_encode_control(buf, cap, AAP_CTL_CONV_AWARENESS, enabled ? 0x01u : 0x02u, 0u, 0u, 0u);
}

int aap_encode_auto_anc_strength(uint8_t *buf, size_t cap, uint8_t strength)
{
    if (strength > 100u) {
        return AAP_ERR_INVALID_ARG;
    }
    return aap_encode_control(buf, cap, AAP_CTL_AUTO_ANC_STRENGTH, strength, 0u, 0u, 0u);
}

int aap_encode_request_keys(uint8_t *buf, size_t cap, uint8_t key_type)
{
    if (buf == NULL) {
        return AAP_ERR_INVALID_ARG;
    }
    if (key_type == 0u || (key_type & (uint8_t)(~(AAP_KEY_TYPE_IRK | AAP_KEY_TYPE_ENC))) != 0u) {
        return AAP_ERR_INVALID_ARG;
    }
    if (cap < AAP_KEY_REQ_LEN) {
        return AAP_ERR_BUF_TOO_SMALL;
    }
    write_hdr_op(buf, AAP_OP_REQUEST_KEYS);
    buf[6] = key_type;
    buf[7] = 0x00u;
    return (int)AAP_KEY_REQ_LEN;
}

/* ---- Decoders ------------------------------------------------------------- */

static int decode_battery(const uint8_t *p, size_t plen, aap_event_t *out)
{
    if (plen < 1u) {
        return AAP_ERR_TRUNCATED;
    }
    uint8_t count = p[0];
    if (count > AAP_MAX_BATTERY_ENTRIES) {
        return AAP_ERR_MALFORMED;
    }
    size_t expected = 1u + (size_t)count * 5u;
    if (plen < expected) {
        return AAP_ERR_TRUNCATED;
    }
    if (plen > expected) {
        return AAP_ERR_MALFORMED;
    }

    out->type = AAP_EVENT_BATTERY;
    out->u.battery.count = count;
    for (size_t i = 0; i < (size_t)count; i++) {
        const uint8_t *e = p + 1u + i * 5u;
        uint8_t comp = e[0];
        uint8_t raw_lvl = e[2];
        uint8_t stat = e[3];
        int8_t lvl = (stat == (uint8_t)AAP_BATT_STATUS_DISCONNECTED || raw_lvl > 100u)
                   ? (int8_t)-1
                   : (int8_t)raw_lvl;
        out->u.battery.entries[i].component = comp;
        out->u.battery.entries[i].level     = lvl;
        out->u.battery.entries[i].raw_level = raw_lvl;
        out->u.battery.entries[i].status    = stat;
    }
    return AAP_OK;
}

static int decode_ear_detection(const uint8_t *p, size_t plen, aap_event_t *out)
{
    if (plen < 2u) {
        return AAP_ERR_TRUNCATED;
    }
    if (plen > 2u) {
        return AAP_ERR_MALFORMED;
    }
    if (p[0] > (uint8_t)AAP_EAR_DISCONNECTED || p[1] > (uint8_t)AAP_EAR_DISCONNECTED) {
        return AAP_ERR_MALFORMED;
    }
    out->type = AAP_EVENT_EAR_DETECTION;
    out->u.ear.primary   = p[0];
    out->u.ear.secondary = p[1];
    return AAP_OK;
}

static int decode_control(const uint8_t *p, size_t plen, aap_event_t *out)
{
    if (plen < 5u) {
        return AAP_ERR_TRUNCATED;
    }
    if (plen > 5u) {
        return AAP_ERR_MALFORMED;
    }
    uint8_t id = p[0];
    if (id == AAP_CTL_LISTENING_MODE) {
        if (p[1] < (uint8_t)AAP_MODE_OFF || p[1] > (uint8_t)AAP_MODE_ADAPTIVE) {
            return AAP_ERR_MALFORMED;
        }
        out->type = AAP_EVENT_LISTENING_MODE;
        out->u.listening_mode.mode = (aap_listening_mode_t)p[1];
        return AAP_OK;
    }
    if (id == AAP_CTL_CONV_AWARENESS) {
        if (p[1] != 0x01u && p[1] != 0x02u) {
            return AAP_ERR_MALFORMED;
        }
        out->type = AAP_EVENT_CONV_AWARENESS;
        out->u.conv_awareness.enabled = (p[1] == 0x01u);
        return AAP_OK;
    }
    out->type = AAP_EVENT_CONTROL;
    out->u.control.id      = id;
    out->u.control.data[0] = p[1];
    out->u.control.data[1] = p[2];
    out->u.control.data[2] = p[3];
    out->u.control.data[3] = p[4];
    return AAP_OK;
}

static bool is_device_info_char(uint8_t c, bool allow_utf8)
{
    if (c >= 0x20u && c <= 0x7Eu) {
        return true;
    }
    if (allow_utf8 && c >= 0x80u) {
        return true;
    }
    return false;
}

static int decode_device_info(const uint8_t *data, size_t len, aap_event_t *out)
{
    /* Real AirPods frames carry a 5-byte preamble after opcode (bytes 6..10),
     * with NUL-separated strings starting at byte 11 (sometimes shifted up to 15). */
    if (len <= 11u) {
        return AAP_ERR_TRUNCATED;
    }

    size_t o = 11u;
    while (o < 16u && o < len && !is_device_info_char(data[o], true)) {
        o++;
    }
    if (o >= len) {
        return AAP_ERR_MALFORMED;
    }

    aap_device_info_t *info = &out->u.device_info;
    char *dst[7] = {
        info->name,
        info->model_number,
        info->manufacturer,
        info->serial_number,
        info->firmware_version,
        info->serial_left,
        info->serial_right
    };
    const size_t cap[7] = {
        sizeof(info->name),
        sizeof(info->model_number),
        sizeof(info->manufacturer),
        sizeof(info->serial_number),
        sizeof(info->firmware_version),
        sizeof(info->serial_left),
        sizeof(info->serial_right)
    };
    const bool allow_utf8[7] = { true, false, false, false, false, false, false };

    uint8_t fields = 0u;
    for (size_t f = 0; f < 7u && o < len; f++) {
        size_t k = 0u;
        bool found_nul = false;
        while (o < len) {
            uint8_t ch = data[o];
            if (ch == 0x00u) {
                found_nul = true;
                o++;
                break;
            }
            if (k + 1u < cap[f] && is_device_info_char(ch, allow_utf8[f])) {
                dst[f][k++] = (char)ch;
            }
            o++;
        }
        dst[f][k] = '\0';
        if (!found_nul && f == 0u) {
            return AAP_ERR_TRUNCATED;
        }
        fields++;
        if (!found_nul) {
            break;
        }
    }

    if (fields == 0u || info->name[0] == '\0') {
        return AAP_ERR_MALFORMED;
    }

    info->field_count = fields;
    out->type = AAP_EVENT_DEVICE_INFO;
    return AAP_OK;
}

static int decode_proximity_keys(const uint8_t *p, size_t plen, aap_event_t *out)
{
    if (plen < 1u) {
        return AAP_ERR_TRUNCATED;
    }
    uint8_t count = p[0];
    if (count == 0u || count > 8u) {
        return AAP_ERR_MALFORMED;
    }

    size_t o = 1u;
    out->type = AAP_EVENT_PROXIMITY_KEYS;
    out->u.keys.count = count;

    for (uint8_t k = 0u; k < count; k++) {
        if (plen - o < 4u) {
            return AAP_ERR_TRUNCATED;
        }
        uint16_t ty = read_le16(p + o);
        uint16_t kl = read_le16(p + o + 2u);
        o += 4u;
        if ((size_t)kl > plen - o) {
            return AAP_ERR_TRUNCATED;
        }
        if (ty == (uint16_t)AAP_KEY_TYPE_ENC) {
            if (kl != 16u) {
                return AAP_ERR_MALFORMED;
            }
            memcpy(out->u.keys.enc_key, p + o, 16u);
            out->u.keys.has_enc_key = true;
        } else if (ty == (uint16_t)AAP_KEY_TYPE_IRK) {
            if (kl != 16u) {
                return AAP_ERR_MALFORMED;
            }
            memcpy(out->u.keys.irk, p + o, 16u);
            out->u.keys.has_irk = true;
        }
        o += (size_t)kl;
    }

    if (o != plen) {
        return AAP_ERR_MALFORMED;
    }
    return AAP_OK;
}

static int decode_ca_speaking(const uint8_t *p, size_t plen, aap_event_t *out)
{
    if (plen < 4u) {
        return AAP_ERR_TRUNCATED;
    }
    if (plen > 4u) {
        return AAP_ERR_MALFORMED;
    }
    if (p[0] != 0x02u || p[1] != 0x00u || p[2] != 0x01u) {
        return AAP_ERR_MALFORMED;
    }
    out->type = AAP_EVENT_CONV_AWARENESS_SPEAKING;
    out->u.ca_speaking.level = p[3];
    out->u.ca_speaking.reduce_volume = (p[3] == 0x01u || p[3] == 0x02u);
    return AAP_OK;
}

int aap_decode(const uint8_t *data, size_t len, aap_event_t *out)
{
    if (data == NULL || out == NULL) {
        return AAP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));

    if (len < AAP_MIN_FRAME_LEN) {
        return AAP_ERR_TRUNCATED;
    }
    if (len > AAP_MAX_PACKET_LEN) {
        return AAP_ERR_MALFORMED;
    }

    uint16_t opcode = read_le16(data + 4u);

    /* Special case: handshake uses header 00 00 04 00 with opcode 0x0001. */
    if (data[0] == 0x00u && data[1] == 0x00u && data[2] == 0x04u && data[3] == 0x00u) {
        if (opcode != AAP_OP_HANDSHAKE) {
            return AAP_ERR_BAD_HEADER;
        }
        if (len < AAP_HANDSHAKE_LEN) {
            return AAP_ERR_TRUNCATED;
        }
        if (len > AAP_HANDSHAKE_LEN) {
            return AAP_ERR_MALFORMED;
        }
        out->type   = AAP_EVENT_HANDSHAKE;
        out->opcode = opcode;
        return AAP_OK;
    }

    if (data[0] != 0x04u || data[1] != 0x00u || data[2] != 0x04u || data[3] != 0x00u) {
        return AAP_ERR_BAD_HEADER;
    }

    out->opcode = opcode;
    const uint8_t *p = data + 6u;
    size_t plen = len - 6u;

    switch (opcode) {
    case AAP_OP_BATTERY:
        return decode_battery(p, plen, out);
    case AAP_OP_EAR_DETECTION:
        return decode_ear_detection(p, plen, out);
    case AAP_OP_CONTROL:
        return decode_control(p, plen, out);
    case AAP_OP_DEVICE_INFO:
        return decode_device_info(data, len, out);
    case AAP_OP_PROXIMITY_KEYS:
        return decode_proximity_keys(p, plen, out);
    case AAP_OP_CA_SPEAKING:
        return decode_ca_speaking(p, plen, out);
    case AAP_OP_SUBSCRIBE:
        if (plen < 4u) {
            return AAP_ERR_TRUNCATED;
        }
        if (plen > 4u) {
            return AAP_ERR_MALFORMED;
        }
        out->type = AAP_EVENT_SUBSCRIBE;
        out->u.subscribe.mask = read_le32(p);
        return AAP_OK;
    case AAP_OP_FEATURES:
        if (plen < 8u) {
            return AAP_ERR_TRUNCATED;
        }
        if (plen > 8u) {
            return AAP_ERR_MALFORMED;
        }
        out->type = AAP_EVENT_FEATURES;
        out->u.features.flags = p[0];
        return AAP_OK;
    case AAP_OP_REQUEST_KEYS:
        if (plen < 2u) {
            return AAP_ERR_TRUNCATED;
        }
        if (plen > 2u) {
            return AAP_ERR_MALFORMED;
        }
        out->type = AAP_EVENT_KEY_REQUEST;
        out->u.key_request.key_type = read_le16(p);
        return AAP_OK;
    default:
        out->type = AAP_EVENT_UNKNOWN;
        out->u.unknown.payload     = (plen > 0u) ? p : NULL;
        out->u.unknown.payload_len = plen;
        return AAP_OK;
    }
}

/* ---- Model capability table ----------------------------------------------- */

#define AAP_F_BASIC (AAP_FEAT_CASE | AAP_FEAT_EAR_DETECT)
#define AAP_F_PRESS (AAP_F_BASIC | AAP_FEAT_PRESS_HOLD)
#define AAP_F_NC1   (AAP_F_PRESS | AAP_FEAT_NC_MODES | AAP_FEAT_ONE_BUD_NC)
#define AAP_F_NC2   (AAP_F_NC1 | AAP_FEAT_ADAPTIVE | AAP_FEAT_CONV_AWARE | AAP_FEAT_CASE_TONE)
#define AAP_F_MAX   (AAP_FEAT_EAR_DETECT | AAP_FEAT_NC_MODES | AAP_FEAT_SINGLE_BATT)

static const aap_model_info_t k_models[] = {
    { 0x0220u, "AirPods (1st generation)", ",A1523,A1722,",       AAP_F_BASIC },
    { 0x0F20u, "AirPods (2nd generation)", ",A2032,A2031,",       AAP_F_BASIC },
    { 0x1320u, "AirPods (3rd generation)", ",A2565,A2564,",       AAP_F_PRESS },
    { 0x1920u, "AirPods 4",                ",A3050,A3053,",       AAP_F_PRESS },
    { 0x1B20u, "AirPods 4 (ANC)",          ",A3054,A3055,",       AAP_F_NC2   },
    { 0x0E20u, "AirPods Pro",              ",A2084,A2083,",       AAP_F_NC1   },
    { 0x1420u, "AirPods Pro 2",            ",A2931,A2699,A2698,", AAP_F_NC2   },
    { 0x2420u, "AirPods Pro 2 (USB-C)",    ",A3047,A3048,A3049,", AAP_F_NC2   },
    { 0x2720u, "AirPods Pro 3",            ",A3064,",             AAP_F_NC2   },
    { 0x0A20u, "AirPods Max",              ",A2096,",             AAP_F_MAX   },
    { 0x1F20u, "AirPods Max (USB-C)",      ",A3184,",             AAP_F_MAX   }
};

static const aap_model_info_t k_unknown_model = {
    0x0000u, "AirPods", "", AAP_F_BASIC
};

static unsigned char ascii_lower(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (unsigned char)(c + ('a' - 'A'));
    }
    return c;
}

static bool ci_contains(const char *haystack, const char *needle)
{
    if (needle[0] == '\0') {
        return true;
    }
    for (const char *h = haystack; *h != '\0'; h++) {
        const char *a = h;
        const char *b = needle;
        while (*a != '\0' && *b != '\0' &&
               ascii_lower((unsigned char)*a) == ascii_lower((unsigned char)*b)) {
            a++;
            b++;
        }
        if (*b == '\0') {
            return true;
        }
    }
    return false;
}

static bool anum_in_list(const char *list, const char *num)
{
    const char *p = list;
    while (*p != '\0') {
        if (*p == ',') {
            p++;
            continue;
        }
        const char *s = p;
        const char *q = num;
        while (*s != '\0' && *s != ',' && *q != '\0' && *s == *q) {
            s++;
            q++;
        }
        if ((*s == '\0' || *s == ',') && *q == '\0') {
            return true;
        }
        while (*p != '\0' && *p != ',') {
            p++;
        }
    }
    return false;
}

const aap_model_info_t *aap_model_find(uint16_t ble_id,
                                       const char *model_number,
                                       const char *name)
{
    const size_t n = sizeof(k_models) / sizeof(k_models[0]);

    if (ble_id != 0u) {
        for (size_t i = 0; i < n; i++) {
            if (k_models[i].ble_id == ble_id) {
                return &k_models[i];
            }
        }
    }
    if (model_number != NULL && model_number[0] != '\0') {
        for (size_t i = 0; i < n; i++) {
            if (anum_in_list(k_models[i].model_numbers, model_number)) {
                return &k_models[i];
            }
        }
    }
    if (name != NULL && name[0] != '\0') {
        if (ci_contains(name, "max")) {
            return &k_models[9];   /* AirPods Max */
        }
        if (ci_contains(name, "pro 3")) {
            return &k_models[8];   /* AirPods Pro 3 */
        }
        if (ci_contains(name, "pro 2")) {
            return &k_models[7];   /* AirPods Pro 2 (USB-C) */
        }
        if (ci_contains(name, "pro")) {
            return &k_models[5];   /* AirPods Pro */
        }
    }
    return &k_unknown_model;
}

bool aap_model_supports_mode(const aap_model_info_t *model,
                             aap_listening_mode_t mode)
{
    if (model == NULL) {
        return false;
    }
    switch (mode) {
    case AAP_MODE_OFF:
    case AAP_MODE_ANC:
    case AAP_MODE_TRANSPARENCY:
        return (model->features & AAP_FEAT_NC_MODES) != 0u;
    case AAP_MODE_ADAPTIVE:
        return (model->features & AAP_FEAT_ADAPTIVE) != 0u;
    default:
        return false;
    }
}

uint8_t aap_model_allowed_mode_mask(const aap_model_info_t *model)
{
    if (model == NULL || (model->features & AAP_FEAT_NC_MODES) == 0u) {
        return 0x00u;
    }
    uint8_t mask = AAP_MODE_MASK_OFF | AAP_MODE_MASK_ANC | AAP_MODE_MASK_TRANSPARENCY;
    if ((model->features & AAP_FEAT_ADAPTIVE) != 0u) {
        mask |= AAP_MODE_MASK_ADAPTIVE;
    }
    return mask;
}
