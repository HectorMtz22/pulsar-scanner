// =============================================================================
//  Kwp2000.h  —  Servicios KWP2000 / ISO 14230
// -----------------------------------------------------------------------------
//  Construye/parsea tramas ISO 14230 sobre KLineTransport y expone los servicios
//  que usa el scanner. Reconstruido a partir del uso en Kwp2000.cpp y
//  ScannerFSM.cpp.
// =============================================================================
#pragma once
#include <Arduino.h>
#include "config.h"
#include "KLineTransport.h"
#include "PidCatalog.h"

// -----------------------------------------------------------------------------
//  Resultado de un intercambio.
// -----------------------------------------------------------------------------
enum class KwpResult : uint8_t {
    OK = 0,         // respuesta positiva válida
    TIMEOUT,        // no llegó nada
    BAD_FORMAT,     // trama incompleta / malformada
    BAD_CHECKSUM,   // checksum no cuadra
    NEGATIVE        // respuesta negativa (0x7F)
};

// -----------------------------------------------------------------------------
//  Respuesta parseada de la ECU.
// -----------------------------------------------------------------------------
struct KwpResponse {
    static constexpr size_t MAX_DATA = 160;

    KwpResult result = KwpResult::TIMEOUT;  // estado del intercambio
    uint8_t   sid    = 0;                    // SID de respuesta (positiva: 0x40|req)
    uint8_t   nrc    = 0;                    // código de rechazo (si NEGATIVE)
    size_t    len    = 0;                    // bytes útiles en data[]
    uint8_t   data[MAX_DATA] = {0};          // payload tras el SID
    uint32_t  rtt_us = 0;                    // round-trip en microsegundos

    bool ok() const { return result == KwpResult::OK; }
};

// -----------------------------------------------------------------------------
//  Cliente KWP2000.
// -----------------------------------------------------------------------------
class Kwp2000 {
public:
    explicit Kwp2000(KLineTransport& t) : _t(t) {}

    // Toma las direcciones/modo del perfil de la moto.
    void begin();

    // --- Establecimiento / cierre del enlace ---
    bool startCommunication();                 // fast init + 0x81
    bool fiveBaudConnect();                     // arranque a 5 baudios
    bool startDiagnosticSession(uint8_t type);  // 0x10 (type 0 = omitir)
    bool stopCommunication();                   // 0x82

    // --- Keep-alive ---
    bool testerPresent(bool wantResponse);      // 0x3E

    // --- Lecturas / acciones ---
    KwpResponse readLocalId(uint8_t lid);       // 0x21 (datos en vivo)
    KwpResponse readEcuId(uint8_t option);      // 0x1A (identificación)
    KwpResponse readDtc();                       // 0x18 (leer fallas)
    KwpResponse clearDtc();                      // 0x14 (borrar fallas)

    // Key bytes negociados en el arranque.
    uint8_t kb1() const { return _kb1; }
    uint8_t kb2() const { return _kb2; }

private:
    static uint8_t checksum(const uint8_t* buf, size_t len);
    size_t      buildFrame(uint8_t* out, const uint8_t* svc, size_t svcLen);
    KwpResponse recvFrame();
    KwpResponse request(const uint8_t* svc, size_t svcLen);  // con reintentos

    KLineTransport& _t;             // capa física

    // Tomado del perfil en begin().
    bool    _addrBytes = true;      // ¿trama con Tgt+Src?
    uint8_t _target    = 0x11;      // dirección destino (ECU)
    uint8_t _source    = 0xF1;      // dirección origen (tester)
    bool    _functional = false;    // direccionamiento funcional vs físico

    // Negociado en el arranque.
    uint8_t _kb1 = 0;
    uint8_t _kb2 = 0;
};
