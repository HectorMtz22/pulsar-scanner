// =============================================================================
//  Kwp2000.cpp
// =============================================================================
#include "Kwp2000.h"

#if LOG_KLINE_HEX
  #define QLOG(...)  Serial.printf(__VA_ARGS__)
#else
  #define QLOG(...)
#endif

void Kwp2000::begin() {
    const BikeProfile& p = catalog::bike();
    _addrBytes  = p.use_addr_bytes;
    _target     = p.target_addr;
    _source     = p.source_addr;
    _functional = p.functional;
}

uint8_t Kwp2000::checksum(const uint8_t* buf, size_t len) {
    uint8_t cs = 0;
    for (size_t i = 0; i < len; i++) cs += buf[i];
    return cs;
}

// -----------------------------------------------------------------------------
//  Construcción de trama ISO 14230
// -----------------------------------------------------------------------------
size_t Kwp2000::buildFrame(uint8_t* out, const uint8_t* svc, size_t svcLen) {
    size_t idx = 0;
    uint8_t addrMode = _addrBytes ? (_functional ? 0b11 : 0b10) : 0b00;

    if (svcLen <= 63) {
        out[idx++] = (addrMode << 6) | (uint8_t)svcLen;     // Fmt con longitud embebida
        if (_addrBytes) { out[idx++] = _target; out[idx++] = _source; }
    } else {
        out[idx++] = (addrMode << 6);                       // Fmt con longitud = 0
        if (_addrBytes) { out[idx++] = _target; out[idx++] = _source; }
        out[idx++] = (uint8_t)svcLen;                       // byte de longitud aparte
    }
    memcpy(out + idx, svc, svcLen);
    idx += svcLen;
    out[idx] = checksum(out, idx);                          // checksum sobre todo lo anterior
    idx++;
    return idx;
}

// -----------------------------------------------------------------------------
//  Recepción y parseo de trama
// -----------------------------------------------------------------------------
KwpResponse Kwp2000::recvFrame() {
    KwpResponse r;
    uint32_t t0 = micros();

    int fmt = _t.readByte(timing::P2_MAX);
    if (fmt < 0) { r.result = KwpResult::TIMEOUT; return r; }

    uint8_t buf[200];
    size_t  n = 0;
    buf[n++] = (uint8_t)fmt;

    uint8_t addrMode = (fmt >> 6) & 0x03;
    bool    hasAddr  = (addrMode == 0b10 || addrMode == 0b11);

    if (hasAddr) {                              // Tgt + Src
        for (int i = 0; i < 2; i++) {
            int b = _t.readByte(timing::P1_INTERBYTE + 10);
            if (b < 0) { r.result = KwpResult::BAD_FORMAT; return r; }
            buf[n++] = (uint8_t)b;
        }
    }

    size_t dataLen = fmt & 0x3F;
    if (dataLen == 0) {                         // longitud en byte aparte
        int lb = _t.readByte(timing::P1_INTERBYTE + 10);
        if (lb < 0) { r.result = KwpResult::BAD_FORMAT; return r; }
        buf[n++] = (uint8_t)lb;
        dataLen = (uint8_t)lb;
    }

    // datos (SID + payload) + checksum
    for (size_t i = 0; i < dataLen + 1; i++) {
        int b = _t.readByte(timing::P1_INTERBYTE + 10);
        if (b < 0) { r.result = KwpResult::BAD_FORMAT; return r; }
        if (n >= sizeof(buf)) { r.result = KwpResult::BAD_FORMAT; return r; }
        buf[n++] = (uint8_t)b;
    }

    r.rtt_us = micros() - t0;

#if LOG_KLINE_HEX
    QLOG("[KWP ] RX:");
    for (size_t i = 0; i < n; i++) QLOG(" %02X", buf[i]);
    QLOG("\n");
#endif

    // Verificar checksum (último byte = suma de los previos).
    uint8_t rxCs = buf[n - 1];
    if (checksum(buf, n - 1) != rxCs) {
        r.result = KwpResult::BAD_CHECKSUM;
        return r;
    }

    // Localizar el SID: tras Fmt[+Tgt+Src][+Len].
    size_t hdr = 1 + (hasAddr ? 2 : 0) + ((fmt & 0x3F) == 0 ? 1 : 0);
    r.sid = buf[hdr];

    if (r.sid == 0x7F) {                        // respuesta negativa
        r.result = KwpResult::NEGATIVE;
        r.nrc = (hdr + 2 < n - 1) ? buf[hdr + 2] : 0;  // [7F][SID_rechazado][NRC]
        return r;
    }

    // Respuesta positiva: copiar payload tras el SID.
    size_t payloadStart = hdr + 1;
    size_t payloadEnd   = n - 1;                // excluye checksum
    r.len = (payloadEnd > payloadStart) ? (payloadEnd - payloadStart) : 0;
    if (r.len > sizeof(r.data)) r.len = sizeof(r.data);
    memcpy(r.data, buf + payloadStart, r.len);
    r.result = KwpResult::OK;
    return r;
}

// -----------------------------------------------------------------------------
//  Intercambio genérico con reintentos
// -----------------------------------------------------------------------------
KwpResponse Kwp2000::request(const uint8_t* svc, size_t svcLen) {
    uint8_t frame[200];
    size_t  flen = buildFrame(frame, svc, svcLen);

    KwpResponse r;
    for (uint8_t attempt = 0; attempt <= timing::MAX_REQ_RETRY; attempt++) {
        _t.flushInput();
        _t.write(frame, flen);              // write() ya consume el eco
        delay(timing::P2_MIN);
        r = recvFrame();
        if (r.result == KwpResult::OK || r.result == KwpResult::NEGATIVE) return r;
        delay(timing::P3_MIN);              // respeta separación antes de reintentar
    }
    return r;
}

// -----------------------------------------------------------------------------
//  Establecimiento del enlace
// -----------------------------------------------------------------------------
bool Kwp2000::startCommunication() {
    _t.fastInitPulse();
    const uint8_t svc[] = { 0x81 };         // StartCommunication
    KwpResponse r = request(svc, sizeof(svc));
    if (r.ok() && r.sid == 0xC1) {          // respuesta positiva con key bytes
        if (r.len >= 2) { _kb1 = r.data[0]; _kb2 = r.data[1]; }
        QLOG("[KWP ] StartCommunication OK (KB %02X %02X)\n", _kb1, _kb2);
        return true;
    }
    QLOG("[KWP ] StartCommunication falló (res=%d sid=%02X)\n", (int)r.result, r.sid);
    return false;
}

bool Kwp2000::fiveBaudConnect() {
    const BikeProfile& p = catalog::bike();
    bool ok = _t.fiveBaudInit(p.five_baud_addr, _kb1, _kb2);
    return ok;
}

bool Kwp2000::startDiagnosticSession(uint8_t type) {
    if (type == 0) return true;             // perfil pide omitirlo
    const uint8_t svc[] = { 0x10, type };   // StartDiagnosticSession
    KwpResponse r = request(svc, sizeof(svc));
    return r.ok() && r.sid == 0x50;
}

bool Kwp2000::stopCommunication() {
    const uint8_t svc[] = { 0x82 };         // StopCommunication
    KwpResponse r = request(svc, sizeof(svc));
    return r.ok() && r.sid == 0xC2;
}

// -----------------------------------------------------------------------------
//  Keep-alive
// -----------------------------------------------------------------------------
bool Kwp2000::testerPresent(bool wantResponse) {
    const uint8_t svc[] = { 0x3E, (uint8_t)(wantResponse ? 0x00 : 0x01) };
    if (!wantResponse) {                    // sin respuesta: sólo emitir
        uint8_t frame[16];
        size_t  flen = buildFrame(frame, svc, sizeof(svc));
        _t.flushInput();
        _t.write(frame, flen);
        return true;
    }
    KwpResponse r = request(svc, sizeof(svc));
    return r.ok() && r.sid == 0x7E;
}

// -----------------------------------------------------------------------------
//  Lectura de datos
// -----------------------------------------------------------------------------
KwpResponse Kwp2000::readLocalId(uint8_t lid) {
    const uint8_t svc[] = { 0x21, lid };    // ReadDataByLocalIdentifier
    return request(svc, sizeof(svc));
}

KwpResponse Kwp2000::readEcuId(uint8_t option) {
    const uint8_t svc[] = { 0x1A, option }; // ReadEcuIdentification
    return request(svc, sizeof(svc));
}

KwpResponse Kwp2000::readDtc() {
    // ReadDiagnosticTroubleCodesByStatus: estado 0x00, grupo 0xFF00 (todos).
    const uint8_t svc[] = { 0x18, 0x00, 0xFF, 0x00 };
    return request(svc, sizeof(svc));
}

KwpResponse Kwp2000::clearDtc() {
    // ClearDiagnosticInformation: grupo 0xFF00 (todos).
    const uint8_t svc[] = { 0x14, 0xFF, 0x00 };
    return request(svc, sizeof(svc));
}
