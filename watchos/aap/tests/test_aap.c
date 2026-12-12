/*
 * test_aap.c - Host unit tests for aap.c (encoders, decoders, error handling, model table).
 */
#include "aap.h"

#include <stdio.h>
#include <string.h>

static int g_pass = 0;
static int g_fail = 0;

static void check(int cond, const char *name)
{
    if (cond) {
        g_pass++;
    } else {
        printf("  FAIL: %s\n", name);
        g_fail++;
    }
}

static void check_bytes(int rc, const uint8_t *actual,
                        const uint8_t *expected, size_t expected_len,
                        const char *name)
{
    int ok = (rc == (int)expected_len) && (memcmp(actual, expected, expected_len) == 0);
    if (!ok) {
        printf("  FAIL: %s (rc=%d, expected_len=%u)\n", name, rc, (unsigned)expected_len);
        g_fail++;
    } else {
        g_pass++;
    }
}

static void test_encoders(void)
{
    uint8_t buf[32];
    int rc;

    /* Handshake */
    static const uint8_t exp_handshake[16] = {
        0x00u,0x00u,0x04u,0x00u, 0x01u,0x00u,0x02u,0x00u,
        0x00u,0x00u,0x00u,0x00u, 0x00u,0x00u,0x00u,0x00u
    };
    rc = aap_encode_handshake(buf, sizeof(buf));
    check_bytes(rc, buf, exp_handshake, sizeof(exp_handshake), "encode handshake");
    check(aap_encode_handshake(buf, 15u) == AAP_ERR_BUF_TOO_SMALL, "handshake buf too small");
    check(aap_encode_handshake(NULL, 16u) == AAP_ERR_INVALID_ARG, "handshake NULL buf");

    /* Subscribe */
    static const uint8_t exp_sub[10] = {
        0x04u,0x00u,0x04u,0x00u, 0x0fu,0x00u, 0xffu,0xffu,0xffu,0xffu
    };
    rc = aap_encode_subscribe(buf, sizeof(buf));
    check_bytes(rc, buf, exp_sub, sizeof(exp_sub), "encode subscribe default");

    static const uint8_t exp_sub_fe[10] = {
        0x04u,0x00u,0x04u,0x00u, 0x0fu,0x00u, 0xffu,0xffu,0xfeu,0xffu
    };
    rc = aap_encode_subscribe_mask(buf, sizeof(buf), 0xFFFEFFFFu);
    check_bytes(rc, buf, exp_sub_fe, sizeof(exp_sub_fe), "encode subscribe custom mask");
    check(aap_encode_subscribe(buf, 9u) == AAP_ERR_BUF_TOO_SMALL, "subscribe buf too small");

    /* Feature enable (0x4D, 14 bytes) */
    static const uint8_t exp_feat_d7[14] = {
        0x04u,0x00u,0x04u,0x00u, 0x4du,0x00u,
        0xd7u,0x00u,0x00u,0x00u, 0x00u,0x00u,0x00u,0x00u
    };
    rc = aap_encode_feature_enable(buf, sizeof(buf), AAP_FEATURES_DEFAULT);
    check_bytes(rc, buf, exp_feat_d7, sizeof(exp_feat_d7), "encode feature_enable 0xD7");

    static const uint8_t exp_feat_ff[14] = {
        0x04u,0x00u,0x04u,0x00u, 0x4du,0x00u,
        0xffu,0x00u,0x00u,0x00u, 0x00u,0x00u,0x00u,0x00u
    };
    rc = aap_encode_feature_enable(buf, sizeof(buf), AAP_FEATURES_LEGACY);
    check_bytes(rc, buf, exp_feat_ff, sizeof(exp_feat_ff), "encode feature_enable 0xFF");
    check(aap_encode_feature_enable(buf, 13u, 0xD7u) == AAP_ERR_BUF_TOO_SMALL, "feature_enable buf too small");

    /* Control commands: all strictly 11 bytes */
    static const uint8_t exp_mode_off[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x0du, 0x01u, 0x00u,0x00u,0x00u
    };
    static const uint8_t exp_mode_anc[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x0du, 0x02u, 0x00u,0x00u,0x00u
    };
    static const uint8_t exp_mode_trans[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x0du, 0x03u, 0x00u,0x00u,0x00u
    };
    static const uint8_t exp_mode_adapt[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x0du, 0x04u, 0x00u,0x00u,0x00u
    };
    check_bytes(aap_encode_listening_mode(buf, sizeof(buf), AAP_MODE_OFF),
                buf, exp_mode_off, 11u, "encode listening mode OFF");
    check_bytes(aap_encode_listening_mode(buf, sizeof(buf), AAP_MODE_ANC),
                buf, exp_mode_anc, 11u, "encode listening mode ANC");
    check_bytes(aap_encode_listening_mode(buf, sizeof(buf), AAP_MODE_TRANSPARENCY),
                buf, exp_mode_trans, 11u, "encode listening mode TRANSPARENCY");
    check_bytes(aap_encode_listening_mode(buf, sizeof(buf), AAP_MODE_ADAPTIVE),
                buf, exp_mode_adapt, 11u, "encode listening mode ADAPTIVE");
    check(aap_encode_listening_mode(buf, sizeof(buf), (aap_listening_mode_t)0) == AAP_ERR_INVALID_ARG,
          "listening mode 0 rejected");
    check(aap_encode_listening_mode(buf, sizeof(buf), (aap_listening_mode_t)5) == AAP_ERR_INVALID_ARG,
          "listening mode 5 rejected");
    check(aap_encode_listening_mode(buf, 10u, AAP_MODE_ANC) == AAP_ERR_BUF_TOO_SMALL,
          "listening mode buf too small");

    /* Listening mode configs (0x1A) */
    static const uint8_t exp_cfgs[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x1au, 0x0fu, 0x00u,0x00u,0x00u
    };
    check_bytes(aap_encode_listening_mode_configs(buf, sizeof(buf), AAP_MODE_MASK_ALL),
                buf, exp_cfgs, 11u, "encode listening mode configs 0x0F");
    check(aap_encode_listening_mode_configs(buf, sizeof(buf), 0x00u) == AAP_ERR_INVALID_ARG,
          "listening mode configs 0 rejected");
    check(aap_encode_listening_mode_configs(buf, sizeof(buf), 0x10u) == AAP_ERR_INVALID_ARG,
          "listening mode configs 0x10 rejected");

    /* One-bud ANC (0x1B) */
    static const uint8_t exp_onebud_on[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x1bu, 0x01u, 0x00u,0x00u,0x00u
    };
    static const uint8_t exp_onebud_off[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x1bu, 0x02u, 0x00u,0x00u,0x00u
    };
    check_bytes(aap_encode_one_bud_anc(buf, sizeof(buf), true),
                buf, exp_onebud_on, 11u, "encode one-bud ANC on");
    check_bytes(aap_encode_one_bud_anc(buf, sizeof(buf), false),
                buf, exp_onebud_off, 11u, "encode one-bud ANC off");

    /* Chime volume (0x1F) */
    static const uint8_t exp_chime_50[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x1fu, 50u, 0x00u,0x00u,0x00u
    };
    check_bytes(aap_encode_chime_volume(buf, sizeof(buf), 50u),
                buf, exp_chime_50, 11u, "encode chime volume 50");
    check(aap_encode_chime_volume(buf, sizeof(buf), 0u) == 11, "encode chime volume 0");
    check(aap_encode_chime_volume(buf, sizeof(buf), 100u) == 11, "encode chime volume 100");
    check(aap_encode_chime_volume(buf, sizeof(buf), 101u) == AAP_ERR_INVALID_ARG,
          "chime volume 101 rejected");

    /* Ear detection (0x0A) */
    static const uint8_t exp_ear_on[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x0au, 0x01u, 0x00u,0x00u,0x00u
    };
    static const uint8_t exp_ear_off[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x0au, 0x02u, 0x00u,0x00u,0x00u
    };
    check_bytes(aap_encode_ear_detection(buf, sizeof(buf), true),
                buf, exp_ear_on, 11u, "encode ear detection on");
    check_bytes(aap_encode_ear_detection(buf, sizeof(buf), false),
                buf, exp_ear_off, 11u, "encode ear detection off");

    /* Conversational Awareness (0x28) */
    static const uint8_t exp_ca_on[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x28u, 0x01u, 0x00u,0x00u,0x00u
    };
    static const uint8_t exp_ca_off[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x28u, 0x02u, 0x00u,0x00u,0x00u
    };
    check_bytes(aap_encode_conv_awareness(buf, sizeof(buf), true),
                buf, exp_ca_on, 11u, "encode conv awareness on");
    check_bytes(aap_encode_conv_awareness(buf, sizeof(buf), false),
                buf, exp_ca_off, 11u, "encode conv awareness off");

    /* AutoANC strength (0x2E) */
    static const uint8_t exp_autoanc[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x2eu, 75u, 0x00u,0x00u,0x00u
    };
    check_bytes(aap_encode_auto_anc_strength(buf, sizeof(buf), 75u),
                buf, exp_autoanc, 11u, "encode auto ANC strength 75");
    check(aap_encode_auto_anc_strength(buf, sizeof(buf), 101u) == AAP_ERR_INVALID_ARG,
          "auto ANC strength 101 rejected");

    /* Generic control invalid id=0 */
    check(aap_encode_control(buf, sizeof(buf), 0u, 1u, 0u, 0u, 0u) == AAP_ERR_INVALID_ARG,
          "control id 0 rejected");

    /* Request keys (0x30) */
    static const uint8_t exp_key_enc[8] = {
        0x04u,0x00u,0x04u,0x00u, 0x30u,0x00u, 0x04u,0x00u
    };
    static const uint8_t exp_key_irk[8] = {
        0x04u,0x00u,0x04u,0x00u, 0x30u,0x00u, 0x01u,0x00u
    };
    check_bytes(aap_encode_request_keys(buf, sizeof(buf), AAP_KEY_TYPE_ENC),
                buf, exp_key_enc, 8u, "encode request ENC_KEY");
    check_bytes(aap_encode_request_keys(buf, sizeof(buf), AAP_KEY_TYPE_IRK),
                buf, exp_key_irk, 8u, "encode request IRK");
    check(aap_encode_request_keys(buf, sizeof(buf), AAP_KEY_TYPE_ENC | AAP_KEY_TYPE_IRK) == 8,
          "encode request both keys");
    check(aap_encode_request_keys(buf, sizeof(buf), 0u) == AAP_ERR_INVALID_ARG,
          "request keys type 0 rejected");
    check(aap_encode_request_keys(buf, sizeof(buf), 0x02u) == AAP_ERR_INVALID_ARG,
          "request keys invalid type 0x02 rejected");
    check(aap_encode_request_keys(buf, 7u, AAP_KEY_TYPE_ENC) == AAP_ERR_BUF_TOO_SMALL,
          "request keys buf too small");
}

static void test_decoders_valid(void)
{
    aap_event_t ev;
    int rc;

    /* 1. Battery (0x0004): Left 85% charging, Right 92% discharging, Case disconnected */
    static const uint8_t pkt_batt[] = {
        0x04u,0x00u,0x04u,0x00u, 0x04u,0x00u,
        0x03u,
        0x04u, 0x01u, 85u, 0x01u, 0x01u,
        0x02u, 0x01u, 92u, 0x02u, 0x01u,
        0x08u, 0x01u, 0x00u, 0x04u, 0x01u
    };
    rc = aap_decode(pkt_batt, sizeof(pkt_batt), &ev);
    check(rc == AAP_OK && ev.type == AAP_EVENT_BATTERY && ev.opcode == AAP_OP_BATTERY,
          "decode battery type & opcode");
    check(ev.u.battery.count == 3u, "decode battery count == 3");
    check(ev.u.battery.entries[0].component == AAP_BATT_COMP_LEFT &&
          ev.u.battery.entries[0].level == 85 &&
          ev.u.battery.entries[0].status == AAP_BATT_STATUS_CHARGING,
          "decode battery left 85% charging");
    check(ev.u.battery.entries[1].component == AAP_BATT_COMP_RIGHT &&
          ev.u.battery.entries[1].level == 92 &&
          ev.u.battery.entries[1].status == AAP_BATT_STATUS_DISCHARGING,
          "decode battery right 92% discharging");
    check(ev.u.battery.entries[2].component == AAP_BATT_COMP_CASE &&
          ev.u.battery.entries[2].level == -1 &&
          ev.u.battery.entries[2].status == AAP_BATT_STATUS_DISCONNECTED,
          "decode battery case disconnected -> -1");

    /* 1b. Battery level boundary: 100 is a level, 101 is out of range (-1, raw kept) */
    static const uint8_t pkt_batt_edge[] = {
        0x04u,0x00u,0x04u,0x00u, 0x04u,0x00u,
        0x02u,
        0x04u, 0x01u, 100u, 0x02u, 0x01u,
        0x02u, 0x01u, 101u, 0x02u, 0x01u
    };
    rc = aap_decode(pkt_batt_edge, sizeof(pkt_batt_edge), &ev);
    check(rc == AAP_OK && ev.u.battery.count == 2u &&
          ev.u.battery.entries[0].level == 100 &&
          ev.u.battery.entries[1].level == -1 && ev.u.battery.entries[1].raw_level == 101u,
          "decode battery level boundary 100 / 101");

    /* 2. Ear detection (0x0006) */
    static const uint8_t pkt_ear[] = {
        0x04u,0x00u,0x04u,0x00u, 0x06u,0x00u, 0x00u, 0x02u
    };
    rc = aap_decode(pkt_ear, sizeof(pkt_ear), &ev);
    check(rc == AAP_OK && ev.type == AAP_EVENT_EAR_DETECTION &&
          ev.u.ear.primary == AAP_EAR_IN_EAR && ev.u.ear.secondary == AAP_EAR_IN_CASE,
          "decode ear detection in-ear + in-case");

    /* 3. Listening mode notification (0x0009, 0x0D) */
    static const uint8_t pkt_mode[] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x0du, 0x04u, 0x00u,0x00u,0x00u
    };
    rc = aap_decode(pkt_mode, sizeof(pkt_mode), &ev);
    check(rc == AAP_OK && ev.type == AAP_EVENT_LISTENING_MODE &&
          ev.u.listening_mode.mode == AAP_MODE_ADAPTIVE,
          "decode listening mode adaptive");

    /* 4. Conversational Awareness toggle (0x0009, 0x28) */
    static const uint8_t pkt_ca_on[] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x28u, 0x01u, 0x00u,0x00u,0x00u
    };
    static const uint8_t pkt_ca_off[] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x28u, 0x02u, 0x00u,0x00u,0x00u
    };
    check(aap_decode(pkt_ca_on, sizeof(pkt_ca_on), &ev) == AAP_OK &&
          ev.type == AAP_EVENT_CONV_AWARENESS && ev.u.conv_awareness.enabled,
          "decode conv awareness on");
    check(aap_decode(pkt_ca_off, sizeof(pkt_ca_off), &ev) == AAP_OK &&
          ev.type == AAP_EVENT_CONV_AWARENESS && !ev.u.conv_awareness.enabled,
          "decode conv awareness off");

    /* 5. Generic control notification (0x0009, 0x16 press-and-hold) */
    static const uint8_t pkt_ctl[] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x16u, 0x01u, 0x05u, 0x00u, 0x00u
    };
    rc = aap_decode(pkt_ctl, sizeof(pkt_ctl), &ev);
    check(rc == AAP_OK && ev.type == AAP_EVENT_CONTROL &&
          ev.u.control.id == AAP_CTL_PRESS_HOLD &&
          ev.u.control.data[0] == 0x01u && ev.u.control.data[1] == 0x05u,
          "decode generic control press-and-hold");

    /* 6. Conversational Awareness speaking event (0x004B) */
    static const uint8_t pkt_spk_lo[] = {
        0x04u,0x00u,0x04u,0x00u, 0x4bu,0x00u, 0x02u,0x00u,0x01u,0x02u
    };
    static const uint8_t pkt_spk_hi[] = {
        0x04u,0x00u,0x04u,0x00u, 0x4bu,0x00u, 0x02u,0x00u,0x01u,0x03u
    };
    check(aap_decode(pkt_spk_lo, sizeof(pkt_spk_lo), &ev) == AAP_OK &&
          ev.type == AAP_EVENT_CONV_AWARENESS_SPEAKING &&
          ev.u.ca_speaking.level == AAP_CA_LEVEL_SPEAKING &&
          ev.u.ca_speaking.reduce_volume,
          "decode CA speaking reduce volume");
    check(aap_decode(pkt_spk_hi, sizeof(pkt_spk_hi), &ev) == AAP_OK &&
          ev.type == AAP_EVENT_CONV_AWARENESS_SPEAKING &&
          ev.u.ca_speaking.level == AAP_CA_LEVEL_RESTORE &&
          !ev.u.ca_speaking.reduce_volume,
          "decode CA speaking restore volume");

    /* 7. Device information (0x001D) with 5-byte preamble + 7 NUL-separated strings */
    static const uint8_t pkt_info[] =
        "\x04\x00\x04\x00\x1d\x00"
        "\x01\x00\x0c\x00\x00"
        "Kai\xe2\x80\x99s AirPods Pro\0"
        "A3048\0"
        "Apple Inc.\0"
        "GN1234567890\0"
        "7A305\0"
        "L-SER-001\0"
        "R-SER-002"; /* trailing NUL comes from string literal */
    rc = aap_decode(pkt_info, sizeof(pkt_info), &ev);
    check(rc == AAP_OK && ev.type == AAP_EVENT_DEVICE_INFO, "decode device info ok");
    check(strcmp(ev.u.device_info.name, "Kai\xe2\x80\x99s AirPods Pro") == 0,
          "device info UTF-8 name");
    check(strcmp(ev.u.device_info.model_number, "A3048") == 0, "device info model A3048");
    check(strcmp(ev.u.device_info.manufacturer, "Apple Inc.") == 0, "device info manufacturer");
    check(strcmp(ev.u.device_info.serial_number, "GN1234567890") == 0, "device info serial");
    check(strcmp(ev.u.device_info.firmware_version, "7A305") == 0, "device info firmware");
    check(strcmp(ev.u.device_info.serial_left, "L-SER-001") == 0, "device info left serial");
    check(strcmp(ev.u.device_info.serial_right, "R-SER-002") == 0, "device info right serial");
    check(ev.u.device_info.field_count == 7u, "device info field_count == 7");

    /* Shifted start (bytes 11..12 non-printable, string starts at byte 13) */
    static const uint8_t pkt_info_shift[] =
        "\x04\x00\x04\x00\x1d\x00"
        "\x01\x00\x0c\x00\x00\x00\x01"
        "MyPods\0A2084";
    rc = aap_decode(pkt_info_shift, sizeof(pkt_info_shift), &ev);
    check(rc == AAP_OK && ev.type == AAP_EVENT_DEVICE_INFO &&
          strcmp(ev.u.device_info.name, "MyPods") == 0 &&
          strcmp(ev.u.device_info.model_number, "A2084") == 0,
          "device info shifted start");

    /* 8. Proximity keys (0x0031): ENC_KEY + IRK */
    static const uint8_t pkt_keys[] = {
        0x04u,0x00u,0x04u,0x00u, 0x31u,0x00u,
        0x02u,
        0x04u,0x00u, 0x10u,0x00u,
        0x00u,0x01u,0x02u,0x03u,0x04u,0x05u,0x06u,0x07u,
        0x08u,0x09u,0x0au,0x0bu,0x0cu,0x0du,0x0eu,0x0fu,
        0x01u,0x00u, 0x10u,0x00u,
        0x10u,0x11u,0x12u,0x13u,0x14u,0x15u,0x16u,0x17u,
        0x18u,0x19u,0x1au,0x1bu,0x1cu,0x1du,0x1eu,0x1fu
    };
    static const uint8_t exp_enc[16] = {
        0x00u,0x01u,0x02u,0x03u,0x04u,0x05u,0x06u,0x07u,
        0x08u,0x09u,0x0au,0x0bu,0x0cu,0x0du,0x0eu,0x0fu
    };
    static const uint8_t exp_irk[16] = {
        0x10u,0x11u,0x12u,0x13u,0x14u,0x15u,0x16u,0x17u,
        0x18u,0x19u,0x1au,0x1bu,0x1cu,0x1du,0x1eu,0x1fu
    };
    rc = aap_decode(pkt_keys, sizeof(pkt_keys), &ev);
    check(rc == AAP_OK && ev.type == AAP_EVENT_PROXIMITY_KEYS &&
          ev.u.keys.count == 2u && ev.u.keys.has_enc_key && ev.u.keys.has_irk &&
          memcmp(ev.u.keys.enc_key, exp_enc, 16u) == 0 &&
          memcmp(ev.u.keys.irk, exp_irk, 16u) == 0,
          "decode proximity keys ENC + IRK");

    /* 9. Round-trip host-originated frames */
    uint8_t buf[32];
    int n = aap_encode_handshake(buf, sizeof(buf));
    check(aap_decode(buf, (size_t)n, &ev) == AAP_OK && ev.type == AAP_EVENT_HANDSHAKE,
          "round-trip handshake");

    n = aap_encode_subscribe_mask(buf, sizeof(buf), 0xFFFEFFFFu);
    check(aap_decode(buf, (size_t)n, &ev) == AAP_OK &&
          ev.type == AAP_EVENT_SUBSCRIBE && ev.u.subscribe.mask == 0xFFFEFFFFu,
          "round-trip subscribe");

    n = aap_encode_feature_enable(buf, sizeof(buf), 0xD7u);
    check(aap_decode(buf, (size_t)n, &ev) == AAP_OK &&
          ev.type == AAP_EVENT_FEATURES && ev.u.features.flags == 0xD7u,
          "round-trip feature_enable");

    n = aap_encode_request_keys(buf, sizeof(buf), AAP_KEY_TYPE_ENC);
    check(aap_decode(buf, (size_t)n, &ev) == AAP_OK &&
          ev.type == AAP_EVENT_KEY_REQUEST && ev.u.key_request.key_type == AAP_KEY_TYPE_ENC,
          "round-trip key request");

    /* 10. Unknown opcodes (e.g. 0x000C, 0x000E, 0x002E, 0x9999) */
    static const uint8_t pkt_unk[] = {
        0x04u,0x00u,0x04u,0x00u, 0x2eu,0x00u, 0xdeu,0xadu,0xbeu,0xefu
    };
    rc = aap_decode(pkt_unk, sizeof(pkt_unk), &ev);
    check(rc == AAP_OK && ev.type == AAP_EVENT_UNKNOWN &&
          ev.opcode == 0x002Eu && ev.u.unknown.payload_len == 4u &&
          ev.u.unknown.payload == pkt_unk + 6u,
          "decode unknown opcode 0x002E");

    static const uint8_t pkt_unk_empty[] = {
        0x04u,0x00u,0x04u,0x00u, 0x0cu,0x00u
    };
    rc = aap_decode(pkt_unk_empty, sizeof(pkt_unk_empty), &ev);
    check(rc == AAP_OK && ev.type == AAP_EVENT_UNKNOWN &&
          ev.opcode == 0x000Cu && ev.u.unknown.payload_len == 0u &&
          ev.u.unknown.payload == NULL,
          "decode unknown opcode 0x000C empty payload");
}

static void test_decoders_errors(void)
{
    aap_event_t ev;

    /* NULL args */
    static const uint8_t hdr[6] = { 0x04u,0x00u,0x04u,0x00u, 0x04u,0x00u };
    check(aap_decode(NULL, 6u, &ev) == AAP_ERR_INVALID_ARG, "decode NULL data");
    check(aap_decode(hdr, 6u, NULL) == AAP_ERR_INVALID_ARG, "decode NULL out");

    /* Short / truncated frames (< 6 bytes) */
    for (size_t l = 0u; l < 6u; l++) {
        check(aap_decode(hdr, l, &ev) == AAP_ERR_TRUNCATED, "decode len < 6 truncated");
    }

    /* Overlong frame (> AAP_MAX_PACKET_LEN) */
    uint8_t huge[AAP_MAX_PACKET_LEN + 1u];
    memset(huge, 0, sizeof(huge));
    huge[0] = 0x04u; huge[2] = 0x04u;
    check(aap_decode(huge, sizeof(huge), &ev) == AAP_ERR_MALFORMED, "decode > MAX_PACKET_LEN");

    /* Bad headers */
    static const uint8_t bad_hdr1[11] = { 0x00u,0x00u,0x00u,0x00u, 0x09u,0x00u, 0x0du,0x02u,0,0,0 };
    static const uint8_t bad_hdr2[11] = { 0x04u,0x00u,0x04u,0x01u, 0x09u,0x00u, 0x0du,0x02u,0,0,0 };
    static const uint8_t bad_hdr3[10] = { 0x00u,0x00u,0x04u,0x00u, 0x04u,0x00u, 0x00u,0,0,0 };
    check(aap_decode(bad_hdr1, sizeof(bad_hdr1), &ev) == AAP_ERR_BAD_HEADER, "bad header zeros");
    check(aap_decode(bad_hdr2, sizeof(bad_hdr2), &ev) == AAP_ERR_BAD_HEADER, "bad header byte3");
    check(aap_decode(bad_hdr3, sizeof(bad_hdr3), &ev) == AAP_ERR_BAD_HEADER,
          "handshake header with non-handshake opcode rejected");

    /* Handshake truncated & overlong */
    static const uint8_t hs_long[17] = { 0,0,4,0, 1,0,2,0, 0,0,0,0, 0,0,0,0, 0 };
    check(aap_decode(hs_long, 15u, &ev) == AAP_ERR_TRUNCATED, "handshake 15 bytes truncated");
    check(aap_decode(hs_long, 17u, &ev) == AAP_ERR_MALFORMED, "handshake 17 bytes overlong");

    /* Battery truncated, overlong, too many entries */
    static const uint8_t batt_1[] = {
        0x04u,0x00u,0x04u,0x00u, 0x04u,0x00u, 0x01u, 0x04u,0x01u,80u,0x02u,0x01u, 0x99u
    };
    check(aap_decode(batt_1, 6u, &ev) == AAP_ERR_TRUNCATED, "battery missing count");
    check(aap_decode(batt_1, 11u, &ev) == AAP_ERR_TRUNCATED, "battery truncated entry");
    check(aap_decode(batt_1, 13u, &ev) == AAP_ERR_MALFORMED, "battery trailing byte overlong");
    static const uint8_t batt_many[7] = { 0x04u,0x00u,0x04u,0x00u, 0x04u,0x00u, 9u };
    check(aap_decode(batt_many, sizeof(batt_many), &ev) == AAP_ERR_MALFORMED, "battery count > 8");

    /* Ear detection truncated, overlong, bad enum */
    static const uint8_t ear_long[9] = { 0x04u,0x00u,0x04u,0x00u, 0x06u,0x00u, 0x00u,0x01u,0x00u };
    check(aap_decode(ear_long, 7u, &ev) == AAP_ERR_TRUNCATED, "ear detection truncated");
    check(aap_decode(ear_long, 9u, &ev) == AAP_ERR_MALFORMED, "ear detection overlong");
    static const uint8_t ear_bad[8] = { 0x04u,0x00u,0x04u,0x00u, 0x06u,0x00u, 0x04u,0x00u };
    check(aap_decode(ear_bad, sizeof(ear_bad), &ev) == AAP_ERR_MALFORMED, "ear detection invalid state");

    /* Control (0x0009): must be strictly 11 bytes */
    static const uint8_t ctl_12[12] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x0du, 0x02u, 0,0,0, 0
    };
    check(aap_decode(ctl_12, 10u, &ev) == AAP_ERR_TRUNCATED, "control 10 bytes truncated");
    check(aap_decode(ctl_12, 12u, &ev) == AAP_ERR_MALFORMED, "control 12 bytes overlong");
    static const uint8_t ctl_bad_mode[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x0du, 0x05u, 0,0,0
    };
    check(aap_decode(ctl_bad_mode, sizeof(ctl_bad_mode), &ev) == AAP_ERR_MALFORMED,
          "control invalid listening mode 5");
    static const uint8_t ctl_bad_ca[11] = {
        0x04u,0x00u,0x04u,0x00u, 0x09u,0x00u, 0x28u, 0x03u, 0,0,0
    };
    check(aap_decode(ctl_bad_ca, sizeof(ctl_bad_ca), &ev) == AAP_ERR_MALFORMED,
          "control invalid conv awareness 3");

    /* CA speaking (0x004B) */
    static const uint8_t spk_long[11] = { 4,0,4,0, 0x4bu,0, 2,0,1,2, 0 };
    check(aap_decode(spk_long, 9u, &ev) == AAP_ERR_TRUNCATED, "CA speaking truncated");
    check(aap_decode(spk_long, 11u, &ev) == AAP_ERR_MALFORMED, "CA speaking overlong");
    static const uint8_t spk_bad[10] = { 4,0,4,0, 0x4bu,0, 2,0,9,2 };
    check(aap_decode(spk_bad, sizeof(spk_bad), &ev) == AAP_ERR_MALFORMED, "CA speaking bad prefix");

    /* Device info (0x001D) */
    static const uint8_t info_short[11] = { 4,0,4,0, 0x1du,0, 1,0,0,0,0 };
    check(aap_decode(info_short, sizeof(info_short), &ev) == AAP_ERR_TRUNCATED,
          "device info 11 bytes truncated");
    static const uint8_t info_nonul[15] = { 4,0,4,0, 0x1du,0, 1,0,0,0,0, 'A','i','r','P' };
    check(aap_decode(info_nonul, sizeof(info_nonul), &ev) == AAP_ERR_TRUNCATED,
          "device info missing NUL truncated");
    static const uint8_t info_zeros[18] = { 4,0,4,0, 0x1du,0, 0,0,0,0,0, 0,0,0,0,0,0,0 };
    check(aap_decode(info_zeros, sizeof(info_zeros), &ev) == AAP_ERR_MALFORMED,
          "device info all zeros malformed");

    /* Proximity keys (0x0031): truncated, huge length overflow guard, wrong key len, trailing byte */
    static const uint8_t key_trunc_hdr[9] = { 4,0,4,0, 0x31u,0, 1, 0x04u, 0x00u };
    check(aap_decode(key_trunc_hdr, sizeof(key_trunc_hdr), &ev) == AAP_ERR_TRUNCATED,
          "keys truncated entry header");
    static const uint8_t key_overflow[11] = { 4,0,4,0, 0x31u,0, 1, 0x04u,0x00u, 0xffu,0xffu };
    check(aap_decode(key_overflow, sizeof(key_overflow), &ev) == AAP_ERR_TRUNCATED,
          "keys 0xFFFF length truncated without overflow");
    static const uint8_t key_badlen[26] = {
        4,0,4,0, 0x31u,0, 1, 0x04u,0x00u, 15u,0x00u,
        0,1,2,3,4,5,6,7,8,9,10,11,12,13,14
    };
    check(aap_decode(key_badlen, sizeof(key_badlen), &ev) == AAP_ERR_MALFORMED,
          "keys ENC_KEY len 15 malformed");
    static const uint8_t key_trailing[28] = {
        4,0,4,0, 0x31u,0, 1, 0x04u,0x00u, 16u,0x00u,
        0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15, 0xAAu
    };
    check(aap_decode(key_trailing, sizeof(key_trailing), &ev) == AAP_ERR_MALFORMED,
          "keys trailing byte overlong");
    static const uint8_t key_zero[7] = { 4,0,4,0, 0x31u,0, 0 };
    check(aap_decode(key_zero, sizeof(key_zero), &ev) == AAP_ERR_MALFORMED,
          "keys count 0 malformed");

    /* Subscribe / Features / Key Request overlong & truncated */
    static const uint8_t sub_11[11] = { 4,0,4,0, 0x0fu,0, 0xffu,0xffu,0xffu,0xffu, 0 };
    check(aap_decode(sub_11, 9u, &ev) == AAP_ERR_TRUNCATED, "subscribe truncated");
    check(aap_decode(sub_11, 11u, &ev) == AAP_ERR_MALFORMED, "subscribe overlong");

    static const uint8_t feat_15[15] = { 4,0,4,0, 0x4du,0, 0xd7u,0,0,0,0,0,0,0, 0 };
    check(aap_decode(feat_15, 13u, &ev) == AAP_ERR_TRUNCATED, "features truncated");
    check(aap_decode(feat_15, 15u, &ev) == AAP_ERR_MALFORMED, "features overlong");

    static const uint8_t kreq_9[9] = { 4,0,4,0, 0x30u,0, 4,0, 0 };
    check(aap_decode(kreq_9, 7u, &ev) == AAP_ERR_TRUNCATED, "key request truncated");
    check(aap_decode(kreq_9, 9u, &ev) == AAP_ERR_MALFORMED, "key request overlong");
}

static void test_model_table(void)
{
    /* By BLE id */
    const aap_model_info_t *m_pro2c = aap_model_find(0x2420u, NULL, NULL);
    check(m_pro2c->ble_id == 0x2420u &&
          (m_pro2c->features & AAP_FEAT_ADAPTIVE) != 0u &&
          (m_pro2c->features & AAP_FEAT_CONV_AWARE) != 0u &&
          aap_model_supports_mode(m_pro2c, AAP_MODE_ADAPTIVE) &&
          aap_model_allowed_mode_mask(m_pro2c) == 0x0Fu,
          "model Pro 2 USB-C capabilities");

    const aap_model_info_t *m_pro1 = aap_model_find(0x0E20u, NULL, NULL);
    check(m_pro1->ble_id == 0x0E20u &&
          (m_pro1->features & AAP_FEAT_NC_MODES) != 0u &&
          (m_pro1->features & AAP_FEAT_ADAPTIVE) == 0u &&
          aap_model_supports_mode(m_pro1, AAP_MODE_ANC) &&
          !aap_model_supports_mode(m_pro1, AAP_MODE_ADAPTIVE) &&
          aap_model_allowed_mode_mask(m_pro1) == 0x07u,
          "model Pro 1 has ANC but no Adaptive");

    const aap_model_info_t *m_ap1 = aap_model_find(0x0220u, NULL, NULL);
    check(m_ap1->ble_id == 0x0220u &&
          (m_ap1->features & AAP_FEAT_NC_MODES) == 0u &&
          !aap_model_supports_mode(m_ap1, AAP_MODE_ANC) &&
          aap_model_allowed_mode_mask(m_ap1) == 0x00u,
          "model AirPods 1 has no NC modes");

    const aap_model_info_t *m_max = aap_model_find(0x0A20u, NULL, NULL);
    check(m_max->ble_id == 0x0A20u &&
          (m_max->features & AAP_FEAT_SINGLE_BATT) != 0u &&
          (m_max->features & AAP_FEAT_CASE) == 0u &&
          (m_max->features & AAP_FEAT_NC_MODES) != 0u &&
          aap_model_allowed_mode_mask(m_max) == 0x07u,
          "model AirPods Max single battery + NC");

    const aap_model_info_t *m_ap4 = aap_model_find(0x1920u, NULL, NULL);
    const aap_model_info_t *m_ap4_anc = aap_model_find(0x1B20u, NULL, NULL);
    check(aap_model_allowed_mode_mask(m_ap4) == 0x00u &&
          aap_model_allowed_mode_mask(m_ap4_anc) == 0x0Fu,
          "AirPods 4 vs AirPods 4 ANC distinction");

    const aap_model_info_t *m_pro3 = aap_model_find(0x2720u, NULL, NULL);
    check(m_pro3->ble_id == 0x2720u && aap_model_allowed_mode_mask(m_pro3) == 0x0Fu,
          "model AirPods Pro 3 capabilities");

    /* By A-number */
    check(aap_model_find(0u, "A3048", NULL)->ble_id == 0x2420u, "lookup by A3048");
    check(aap_model_find(0u, "A3064", NULL)->ble_id == 0x2720u, "lookup by A3064");
    check(aap_model_find(0u, "A2096", NULL)->ble_id == 0x0A20u, "lookup by A2096");
    check(aap_model_find(0u, "A304", NULL)->ble_id == 0x0000u, "partial A-number must not match");

    /* By name (case-insensitive) */
    check(aap_model_find(0u, NULL, "Kai's AirPods Pro 2")->ble_id == 0x2420u, "lookup by name Pro 2");
    check(aap_model_find(0u, NULL, "My AIRPODS PRO 3")->ble_id == 0x2720u, "lookup by name Pro 3");
    check(aap_model_find(0u, NULL, "Studio AirPods Max")->ble_id == 0x0A20u, "lookup by name Max");
    check(aap_model_find(0u, NULL, "AirPods Pro")->ble_id == 0x0E20u, "lookup by name Pro");

    /* Fallback unknown */
    const aap_model_info_t *m_unk = aap_model_find(0u, NULL, NULL);
    check(m_unk != NULL && m_unk->ble_id == 0u &&
          (m_unk->features & AAP_FEAT_NC_MODES) == 0u &&
          (m_unk->features & AAP_FEAT_CASE) != 0u,
          "unknown model conservative fallback");
    check(!aap_model_supports_mode(NULL, AAP_MODE_ANC) &&
          aap_model_allowed_mode_mask(NULL) == 0x00u,
          "NULL model safe");
}

int main(void)
{
    test_encoders();
    test_decoders_valid();
    test_decoders_errors();
    test_model_table();
    printf("test_aap: PASS=%d FAIL=%d\n", g_pass, g_fail);
    return g_fail != 0 ? 1 : 0;
}
