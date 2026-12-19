/*
 * Sppro.h - optional thin C++/Arduino wrapper around the portable C core.
 *
 * Header-only and guarded by ARDUINO, so it compiles to nothing on non-Arduino
 * platforms (where you use the C API in sppro_core.h directly with your own
 * sppro_transport_t callbacks). The class wraps any Arduino Stream, so it works
 * over HardwareSerial (Serial1/Serial2), SoftwareSerial, or a networked client
 * (WiFiClient/EthernetClient) without any per-transport code.
 *
 *   #include <Sppro.h>
 *   Sppro sp(Serial2);
 *   void setup() { Serial2.begin(57600, SERIAL_8N1, 16, 17);
 *                  sp.login(""); sp.readScales(); }
 *   void loop()  { Serial.println(sp.value("BatteryVolts")); }
 *
 * Note: on 8-bit AVR `double` is 32-bit float, so very large Wh accumulators
 * lose some precision (fine for display).
 */
#ifndef SPPRO_CPP_H
#define SPPRO_CPP_H

#ifdef ARDUINO

#include <Arduino.h>
#include <math.h>

extern "C" {
#include "sppro_core.h"
}

class Sppro {
public:
    /* Wrap any Arduino Stream (HardwareSerial, SoftwareSerial, Client, ...).
     * Configure the stream's baud/pins yourself before calling login(). */
    explicit Sppro(Stream &io, unsigned long readTimeoutMs = 200)
        : _io(io), _timeout(readTimeoutMs)
    {
        _t.read = &Sppro::readCb;
        _t.write = &Sppro::writeCb;
        _t.ctx = this;
    }

    /* MD5 challenge/response login. pw is the inverter serial-port password
     * ("" if none). Returns SPPRO_OK or a negative sppro_status_t. */
    int login(const char *pw = "") { return sppro_session_login(&_t, pw); }

    /* Read the device scale factors once after login; cached for read()/value(). */
    int readScales() { return sppro_session_read_scales(&_t, &_scales); }

    const sppro_scales_t &scales() const { return _scales; }
    const sppro_transport_t &transport() const { return _t; }

    /* Read a register by its selpi name into out. Returns SPPRO_OK,
     * SPPRO_ERR_UNKNOWN for a bad name, or a negative I/O error. */
    int read(const char *name, double &out)
    {
        const sppro_reg_t *reg = sppro_reg_by_name(name);
        if (!reg) return SPPRO_ERR_UNKNOWN;
        return sppro_session_read(&_t, reg, &_scales, &out);
    }

    /* Convenience: returns the scaled value, or NAN on any error. */
    double value(const char *name)
    {
        double v;
        return read(name, v) == SPPRO_OK ? v : NAN;
    }

    /* For SPPRO_C_SHUNT_NAME registers: returns the label, or "Error". */
    const char *name(const char *reg_name)
    {
        double v;
        if (read(reg_name, v) != SPPRO_OK) return "Error";
        return sppro_shunt_name((int)v);
    }

private:
    static int readCb(void *ctx, uint8_t *buf, size_t len)
    {
        Sppro *self = static_cast<Sppro *>(ctx);
        Stream &io = self->_io;
        size_t n = 0;
        unsigned long start = millis();
        while (n < len && (millis() - start) < self->_timeout) {
            while (io.available() && n < len) {
                int c = io.read();
                if (c < 0) break;
                buf[n++] = (uint8_t)c;
                start = millis();
            }
            if (n == 0) delay(1);
            else break;
        }
        return (int)n; /* 0 on timeout */
    }

    static int writeCb(void *ctx, const uint8_t *buf, size_t len)
    {
        return (int)static_cast<Sppro *>(ctx)->_io.write(buf, len);
    }

    Stream           &_io;
    unsigned long      _timeout;
    sppro_transport_t  _t;
    sppro_scales_t     _scales;
};

#endif /* ARDUINO */
#endif /* SPPRO_CPP_H */
