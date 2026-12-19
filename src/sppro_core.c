/*
 * sppro_core.c - Portable C parser for Selectronic SP PRO serial data.
 * See sppro_core.h for the protocol summary and credits (ported from neerolyte/selpi).
 */
#include "sppro_core.h"
#include "md5.h"
#include <math.h>
#include <string.h>

/* ----- CRC: reflected CRC-CCITT ("Kermit"), table from selpi memory/crc.py --- */

static const uint16_t SPPRO_FCS[256] = {
    0x0000,0x1189,0x2312,0x329b,0x4624,0x57ad,0x6536,0x74bf,0x8c48,0x9dc1,0xaf5a,0xbed3,0xca6c,0xdbe5,0xe97e,0xf8f7,
    0x1081,0x0108,0x3393,0x221a,0x56a5,0x472c,0x75b7,0x643e,0x9cc9,0x8d40,0xbfdb,0xae52,0xdaed,0xcb64,0xf9ff,0xe876,
    0x2102,0x308b,0x0210,0x1399,0x6726,0x76af,0x4434,0x55bd,0xad4a,0xbcc3,0x8e58,0x9fd1,0xeb6e,0xfae7,0xc87c,0xd9f5,
    0x3183,0x200a,0x1291,0x0318,0x77a7,0x662e,0x54b5,0x453c,0xbdcb,0xac42,0x9ed9,0x8f50,0xfbef,0xea66,0xd8fd,0xc974,
    0x4204,0x538d,0x6116,0x709f,0x0420,0x15a9,0x2732,0x36bb,0xce4c,0xdfc5,0xed5e,0xfcd7,0x8868,0x99e1,0xab7a,0xbaf3,
    0x5285,0x430c,0x7197,0x601e,0x14a1,0x0528,0x37b3,0x263a,0xdecd,0xcf44,0xfddf,0xec56,0x98e9,0x8960,0xbbfb,0xaa72,
    0x6306,0x728f,0x4014,0x519d,0x2522,0x34ab,0x0630,0x17b9,0xef4e,0xfec7,0xcc5c,0xddd5,0xa96a,0xb8e3,0x8a78,0x9bf1,
    0x7387,0x620e,0x5095,0x411c,0x35a3,0x242a,0x16b1,0x0738,0xffcf,0xee46,0xdcdd,0xcd54,0xb9eb,0xa862,0x9af9,0x8b70,
    0x8408,0x9581,0xa71a,0xb693,0xc22c,0xd3a5,0xe13e,0xf0b7,0x0840,0x19c9,0x2b52,0x3adb,0x4e64,0x5fed,0x6d76,0x7cff,
    0x9489,0x8500,0xb79b,0xa612,0xd2ad,0xc324,0xf1bf,0xe036,0x18c1,0x0948,0x3bd3,0x2a5a,0x5ee5,0x4f6c,0x7df7,0x6c7e,
    0xa50a,0xb483,0x8618,0x9791,0xe32e,0xf2a7,0xc03c,0xd1b5,0x2942,0x38cb,0x0a50,0x1bd9,0x6f66,0x7eef,0x4c74,0x5dfd,
    0xb58b,0xa402,0x9699,0x8710,0xf3af,0xe226,0xd0bd,0xc134,0x39c3,0x284a,0x1ad1,0x0b58,0x7fe7,0x6e6e,0x5cf5,0x4d7c,
    0xc60c,0xd785,0xe51e,0xf497,0x8028,0x91a1,0xa33a,0xb2b3,0x4a44,0x5bcd,0x6956,0x78df,0x0c60,0x1de9,0x2f72,0x3efb,
    0xd68d,0xc704,0xf59f,0xe416,0x90a9,0x8120,0xb3bb,0xa232,0x5ac5,0x4b4c,0x79d7,0x685e,0x1ce1,0x0d68,0x3ff3,0x2e7a,
    0xe70e,0xf687,0xc41c,0xd595,0xa12a,0xb0a3,0x8238,0x93b1,0x6b46,0x7acf,0x4854,0x59dd,0x2d62,0x3ceb,0x0e70,0x1ff9,
    0xf78f,0xe606,0xd49d,0xc514,0xb1ab,0xa022,0x92b9,0x8330,0x7bc7,0x6a4e,0x58d5,0x495c,0x3de3,0x2c6a,0x1ef1,0x0f78
};

uint16_t sppro_crc16(const uint8_t *msg, size_t len)
{
    uint16_t n = 0;
    size_t i;
    for (i = 0; i < len; i++)
        n = (uint16_t)((n >> 8) ^ SPPRO_FCS[(n ^ msg[i]) & 0xff]);
    return n;
}

/* ----- little-endian word access ----------------------------------------- */

uint16_t sppro_u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
int16_t  sppro_s16(const uint8_t *p) { return (int16_t)sppro_u16(p); }
uint32_t sppro_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
int32_t  sppro_s32(const uint8_t *p) { return (int32_t)sppro_u32(p); }

static void put_u16le(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put_u32le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* ----- frame build / parse ------------------------------------------------ */

/* Build the 8-byte header: type | (words-1) | addr[4] | crc16(first 6). */
static void build_header(uint8_t *out, uint8_t type, uint32_t address, int words)
{
    out[0] = type;
    out[1] = (uint8_t)(words - 1);
    put_u32le(out + 2, address);
    put_u16le(out + 6, sppro_crc16(out, 6));
}

int sppro_build_query(uint8_t *out, size_t out_cap, uint32_t address, int words)
{
    if (!out || words < 1 || words > SPPRO_MAX_WORDS)
        return SPPRO_ERR_ARG;
    if (out_cap < 8)
        return SPPRO_ERR_BUFFER;
    build_header(out, 'Q', address, words);
    return 8;
}

int sppro_build_write(uint8_t *out, size_t out_cap, uint32_t address,
                      const uint8_t *data, size_t data_len)
{
    size_t total;
    int words;
    if (!out || !data || data_len < 2 || (data_len & 1))
        return SPPRO_ERR_ARG;
    words = (int)(data_len / 2);
    if (words > SPPRO_MAX_WORDS)
        return SPPRO_ERR_ARG;
    total = 8 + data_len + 2;
    if (out_cap < total)
        return SPPRO_ERR_BUFFER;
    build_header(out, 'W', address, words);
    memcpy(out + 8, data, data_len);
    put_u16le(out + 8 + data_len, sppro_crc16(out, 8 + data_len));
    return (int)total;
}

size_t sppro_query_response_len(int words)
{
    return (size_t)(8 + words * 2 + 2);
}

int sppro_parse_query_response(const uint8_t *resp, size_t resp_len,
                               uint32_t address, int words,
                               const uint8_t **data_out, size_t *data_len_out)
{
    if (!resp || words < 1 || words > SPPRO_MAX_WORDS)
        return SPPRO_ERR_ARG;
    if (resp_len != sppro_query_response_len(words))
        return SPPRO_ERR_LENGTH;
    if (sppro_crc16(resp, resp_len) != 0)
        return SPPRO_ERR_CRC;
    if (resp[0] != 'Q' || resp[1] != (uint8_t)(words - 1) ||
        sppro_u32(resp + 2) != address)
        return SPPRO_ERR_ECHO;
    if (data_out) *data_out = resp + 8;
    if (data_len_out) *data_len_out = (size_t)words * 2;
    return SPPRO_OK;
}

/* ----- register map ------------------------------------------------------- */

const sppro_reg_t SPPRO_REGISTERS[] = {
    /* Scale factors (raw, read first; feed sppro_scales_t). */
    { "CommonScaleForAcVolts",    41000,  SPPRO_T_U16, SPPRO_C_RAW,         "",   "AC volts scale" },
    { "CommonScaleForAcCurrent",  41001,  SPPRO_T_U16, SPPRO_C_RAW,         "",   "AC current scale" },
    { "CommonScaleForDcVolts",    41002,  SPPRO_T_U16, SPPRO_C_RAW,         "",   "DC volts scale" },
    { "CommonScaleForDcCurrent",  41003,  SPPRO_T_U16, SPPRO_C_RAW,         "",   "DC current scale" },
    { "CommonScaleForTemperature",41004,  SPPRO_T_U16, SPPRO_C_RAW,         "",   "Temperature scale" },
    /* Live measurements. */
    { "BatteryVolts",             0xa05c, SPPRO_T_U16, SPPRO_C_DC_V,        "V",  "Battery volts" },
    { "BatteryTemperature",       0xa03c, SPPRO_T_U16, SPPRO_C_TEMPERATURE,"C",  "Battery temperature" },
    { "DCBatteryPower",           0xa02f, SPPRO_T_S32, SPPRO_C_DC_W,        "W",  "Battery power" },
    { "BattSocPercent",           41089,  SPPRO_T_U16, SPPRO_C_PERCENT,    "%",  "Battery state of charge" },
    { "LoadAcPower",              41107,  SPPRO_T_U32, SPPRO_C_AC_W,        "W",  "AC load power" },
    { "CombinedKacoAcPowerHiRes", 0xa3a8, SPPRO_T_U32, SPPRO_C_AC_W,        "W",  "AC solar power" },
    { "ACGeneratorPower",         41098,  SPPRO_T_S16, SPPRO_C_AC_W_SIGNED,"W",  "AC generator power" },
    { "Shunt1Power",              0xa088, SPPRO_T_S16, SPPRO_C_DC_W,        "W",  "Shunt 1 power" },
    { "Shunt2Power",              0xa089, SPPRO_T_S16, SPPRO_C_DC_W,        "W",  "Shunt 2 power" },
    { "Shunt1Name",               0xc109, SPPRO_T_S16, SPPRO_C_SHUNT_NAME, "",   "Shunt 1 name" },
    { "Shunt2Name",               0xc10a, SPPRO_T_S16, SPPRO_C_SHUNT_NAME, "",   "Shunt 2 name" },
    /* Energy counters. */
    { "DCkWhInToday",             41135,  SPPRO_T_U32, SPPRO_C_DC_WH,      "Wh", "DC energy in today" },
    { "DCkWhOutToday",            41137,  SPPRO_T_U32, SPPRO_C_DC_WH,      "Wh", "DC energy out today" },
    { "BattInkWhTotalAcc",        41354,  SPPRO_T_U32, SPPRO_C_DC_WH,      "Wh", "Battery in energy total" },
    { "BattOutkWhTotalAcc",       41381,  SPPRO_T_U32, SPPRO_C_DC_WH,      "Wh", "Battery out energy total" },
    { "ACLoadkWhTotalAcc",        41438,  SPPRO_T_U32, SPPRO_C_AC_WH,      "Wh", "AC load energy total" },
    { "TotalKacokWhTotalAcc",     41519,  SPPRO_T_U32, SPPRO_C_AC_WH,      "Wh", "AC solar energy total" },
};
const size_t SPPRO_REGISTER_COUNT = sizeof(SPPRO_REGISTERS) / sizeof(SPPRO_REGISTERS[0]);

const sppro_reg_t *sppro_reg_by_name(const char *name)
{
    size_t i;
    if (!name) return NULL;
    for (i = 0; i < SPPRO_REGISTER_COUNT; i++)
        if (strcmp(SPPRO_REGISTERS[i].name, name) == 0)
            return &SPPRO_REGISTERS[i];
    return NULL;
}

int sppro_type_words(sppro_type_t type)
{
    return (type == SPPRO_T_U32 || type == SPPRO_T_S32) ? 2 : 1;
}

int sppro_parse_scales(const uint8_t *data, size_t data_len, sppro_scales_t *out)
{
    if (!data || !out || data_len < 12)
        return SPPRO_ERR_ARG;
    out->ac_volts          = sppro_u16(data + 0);
    out->ac_current        = sppro_u16(data + 2);
    out->dc_volts          = sppro_u16(data + 4);
    out->dc_current        = sppro_u16(data + 6);
    out->temperature       = sppro_u16(data + 8);
    out->internal_voltages = sppro_u16(data + 10);
    return SPPRO_OK;
}

/* ----- unit conversion (selpi memory/converter.py) ------------------------ */

#define SPPRO_MAGIC 32768.0

double sppro_convert(sppro_conv_t conv, double raw, const sppro_scales_t *s)
{
    double acv = s ? (double)s->ac_volts : 0.0;
    double aci = s ? (double)s->ac_current : 0.0;
    double dcv = s ? (double)s->dc_volts : 0.0;
    double dci = s ? (double)s->dc_current : 0.0;
    double tmp = s ? (double)s->temperature : 0.0;

    switch (conv) {
    case SPPRO_C_AC_W:        return raw * acv * aci / (SPPRO_MAGIC * 800.0);
    case SPPRO_C_AC_W_SIGNED: return raw * acv * aci / (SPPRO_MAGIC * 100.0);
    case SPPRO_C_AC_WH:       return raw * 24.0 * acv * aci / (SPPRO_MAGIC * 100.0);
    case SPPRO_C_DC_W:        return raw * dcv * dci / (SPPRO_MAGIC * 100.0);
    case SPPRO_C_DC_WH:       return raw * 24.0 * dcv * dci / (SPPRO_MAGIC * 100.0);
    case SPPRO_C_DC_V:        return raw * dcv / (SPPRO_MAGIC * 10.0);
    case SPPRO_C_TEMPERATURE: return raw * tmp / SPPRO_MAGIC;
    case SPPRO_C_PERCENT:     return raw / 256.0;
    case SPPRO_C_RAW:
    case SPPRO_C_SHUNT_NAME:
    default:                  return raw;
    }
}

double sppro_decode(const sppro_reg_t *reg, const uint8_t *data,
                    const sppro_scales_t *scales)
{
    double raw = 0.0;
    if (!reg || !data) return 0.0;
    switch (reg->type) {
    case SPPRO_T_U16: raw = (double)sppro_u16(data); break;
    case SPPRO_T_S16: raw = (double)sppro_s16(data); break;
    case SPPRO_T_U32: raw = (double)sppro_u32(data); break;
    case SPPRO_T_S32: raw = (double)sppro_s32(data); break;
    }
    if (reg->conv == SPPRO_C_TEMPERATURE && raw == (double)SPPRO_TEMP_NO_SENSOR)
        return NAN;
    return sppro_convert(reg->conv, raw, scales);
}

static const char *const SPPRO_SHUNT_NAMES[] = {
    "None", "Solar", "Wind", "Hydro", "Charger", "Load",
    "Dual", "Multiple SP PROs", "Log Only", "System SoC", "Direct SoC Input"
};

const char *sppro_shunt_name(int raw)
{
    if (raw >= 0 && (size_t)raw < sizeof(SPPRO_SHUNT_NAMES) / sizeof(SPPRO_SHUNT_NAMES[0]))
        return SPPRO_SHUNT_NAMES[raw];
    return "Error";
}

/* ----- login response (pure) ---------------------------------------------- */

void sppro_login_response(const uint8_t seed[16], const char *password,
                          uint8_t out[16])
{
    uint8_t buf[48];
    uint8_t digest[16];
    size_t i, plen;

    memcpy(buf, seed, 16);
    /* Pad/truncate the password to 32 bytes with spaces (Python str.ljust). */
    plen = password ? strlen(password) : 0;
    if (plen > 32) plen = 32;
    memcpy(buf + 16, password, plen);
    for (i = 16 + plen; i < 48; i++)
        buf[i] = ' ';

    sppro_md5(buf, sizeof(buf), digest);

    /* Swap each adjacent byte pair (Selectronic's endian quirk). */
    for (i = 0; i < 16; i += 2) {
        out[i]     = digest[i + 1];
        out[i + 1] = digest[i];
    }
}

/* ----- transport-based session ------------------------------------------- */

/* Consecutive empty reads tolerated before giving up (the host transport's
 * read should block briefly with a timeout and return 0 on timeout). */
#define SPPRO_MAX_EMPTY 100

static int write_all(const sppro_transport_t *t, const uint8_t *buf, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        int n = t->write(t->ctx, buf + sent, len - sent);
        if (n < 0) return SPPRO_ERR_IO;
        if (n == 0) return SPPRO_ERR_IO; /* a blocking writer should not return 0 */
        sent += (size_t)n;
    }
    return SPPRO_OK;
}

static int read_exact(const sppro_transport_t *t, uint8_t *buf, size_t len)
{
    size_t got = 0;
    int empty = 0;
    while (got < len) {
        int n = t->read(t->ctx, buf + got, len - got);
        if (n < 0) return SPPRO_ERR_IO;
        if (n == 0) {
            if (++empty >= SPPRO_MAX_EMPTY) return SPPRO_ERR_IO;
            continue;
        }
        empty = 0;
        got += (size_t)n;
    }
    return SPPRO_OK;
}

int sppro_session_query(const sppro_transport_t *t, uint32_t address, int words,
                        uint8_t *data_out, size_t data_cap)
{
    uint8_t req[8];
    uint8_t resp[SPPRO_MAX_FRAME];
    const uint8_t *data;
    size_t data_len, resp_len;
    int rc;

    if (!t || !t->read || !t->write || words < 1 || words > SPPRO_MAX_WORDS)
        return SPPRO_ERR_ARG;
    resp_len = sppro_query_response_len(words);
    if (resp_len > sizeof(resp))
        return SPPRO_ERR_BUFFER;

    if (sppro_build_query(req, sizeof(req), address, words) < 0)
        return SPPRO_ERR_ARG;
    rc = write_all(t, req, sizeof(req));
    if (rc != SPPRO_OK) return rc;
    rc = read_exact(t, resp, resp_len);
    if (rc != SPPRO_OK) return rc;

    rc = sppro_parse_query_response(resp, resp_len, address, words, &data, &data_len);
    if (rc != SPPRO_OK) return rc;
    if (data_out) {
        if (data_cap < data_len) return SPPRO_ERR_BUFFER;
        memcpy(data_out, data, data_len);
    }
    return (int)data_len;
}

int sppro_session_write(const sppro_transport_t *t, uint32_t address,
                        const uint8_t *data, size_t data_len)
{
    uint8_t req[SPPRO_MAX_FRAME];
    uint8_t echo[SPPRO_MAX_FRAME];
    int req_len, rc;

    if (!t || !t->read || !t->write)
        return SPPRO_ERR_ARG;
    req_len = sppro_build_write(req, sizeof(req), address, data, data_len);
    if (req_len < 0) return req_len;

    rc = write_all(t, req, (size_t)req_len);
    if (rc != SPPRO_OK) return rc;
    rc = read_exact(t, echo, (size_t)req_len);
    if (rc != SPPRO_OK) return rc;
    if (memcmp(req, echo, (size_t)req_len) != 0)
        return SPPRO_ERR_ECHO;
    return SPPRO_OK;
}

int sppro_session_login(const sppro_transport_t *t, const char *password)
{
    uint8_t seed[16];
    uint8_t response[16];
    uint8_t status[2];
    int rc;

    rc = sppro_session_query(t, SPPRO_ADDR_LOGIN_HASH, 8, seed, sizeof(seed));
    if (rc < 0) return rc;

    sppro_login_response(seed, password, response);

    rc = sppro_session_write(t, SPPRO_ADDR_LOGIN_HASH, response, sizeof(response));
    if (rc != SPPRO_OK) return rc;

    rc = sppro_session_query(t, SPPRO_ADDR_LOGIN_STATUS, 1, status, sizeof(status));
    if (rc < 0) return rc;
    if (sppro_u16(status) != 1)
        return SPPRO_ERR_LOGIN;
    return SPPRO_OK;
}

int sppro_session_read_scales(const sppro_transport_t *t, sppro_scales_t *out)
{
    uint8_t data[12];
    int rc;
    if (!out) return SPPRO_ERR_ARG;
    rc = sppro_session_query(t, SPPRO_ADDR_SCALES, 6, data, sizeof(data));
    if (rc < 0) return rc;
    return sppro_parse_scales(data, sizeof(data), out);
}

int sppro_session_read(const sppro_transport_t *t, const sppro_reg_t *reg,
                       const sppro_scales_t *scales, double *value_out)
{
    uint8_t data[4];
    int words, rc;
    if (!reg || !value_out) return SPPRO_ERR_ARG;
    words = sppro_type_words(reg->type);
    rc = sppro_session_query(t, reg->address, words, data, sizeof(data));
    if (rc < 0) return rc;
    *value_out = sppro_decode(reg, data, scales);
    return SPPRO_OK;
}
