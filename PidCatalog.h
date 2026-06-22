// =============================================================================
//  PidCatalog.h  —  Perfil de la moto + mapa de PIDs + DTCs   ← CALIBRACIÓN
// -----------------------------------------------------------------------------
//  Declara los tipos específicos de la moto y la API del catálogo. La pieza
//  dependiente de la ECU está aislada en PidCatalog.cpp. Reconstruido a partir
//  del uso en PidCatalog.cpp, Kwp2000.cpp y ScannerFSM.cpp.
// =============================================================================
#pragma once
#include <Arduino.h>
#include "Telemetry.h"

// -----------------------------------------------------------------------------
//  Método de arranque del enlace K-Line.
// -----------------------------------------------------------------------------
enum class InitMethod : uint8_t {
    FAST = 0,       // fast init ISO 14230 (pulso 25/25 ms + StartCommunication)
    FIVE_BAUD       // arranque a 5 baudios (dirección a 200 ms/bit)
};

// -----------------------------------------------------------------------------
//  Perfil de la moto. El orden de los campos debe coincidir con el inicializador
//  posicional de PROFILE en PidCatalog.cpp.
// -----------------------------------------------------------------------------
struct BikeProfile {
    const char* name;            // nombre legible
    InitMethod  init;            // FAST o FIVE_BAUD
    uint8_t     five_baud_addr;  // dirección para arranque a 5 baud (típico 0x33)
    bool        use_addr_bytes;  // ¿la trama lleva Tgt+Src?
    uint8_t     target_addr;     // dirección destino (ECU), p. ej. 0x11
    uint8_t     source_addr;     // dirección origen (tester), p. ej. 0xF1
    bool        functional;      // direccionamiento funcional (true) o físico (false)
    uint8_t     diag_session;    // tipo de StartDiagnosticSession; 0 para omitir
};

// -----------------------------------------------------------------------------
//  Un campo dentro de un bloque de datos en vivo. El orden debe coincidir con el
//  inicializador posicional de REC1_FIELDS/REC2_FIELDS en PidCatalog.cpp.
// -----------------------------------------------------------------------------
struct PidField {
    Signal      sig;          // a qué señal alimenta
    uint8_t     offset;       // posición (en bytes) dentro del payload
    uint8_t     len;          // 1 o 2 bytes
    bool        big_endian;   // true: byte alto primero (solo si len == 2)
    float       scale;        // crudo * scale + bias = ingeniería
    float       bias;
    const char* label;        // etiqueta para el dashboard
    const char* unit;         // unidad para el dashboard
};

// -----------------------------------------------------------------------------
//  Un bloque (Local Identifier) que la ECU devuelve de golpe.
// -----------------------------------------------------------------------------
struct LiveRecord {
    uint8_t         local_id;     // identificador del bloque (servicio 0x21)
    const char*     name;         // nombre legible
    const PidField* fields;       // arreglo de campos
    uint8_t         field_count;  // número de campos
};

// -----------------------------------------------------------------------------
//  API del catálogo.
// -----------------------------------------------------------------------------
namespace catalog {
    // Perfil de la moto activa.
    const BikeProfile& bike();

    // Bloques de datos en vivo (round-robin). Devuelve el arreglo y fija count.
    const LiveRecord* liveRecords(uint8_t& count);

    // Decodifica un bloque crudo dentro de Telemetry. Devuelve campos aplicados.
    uint8_t decodeRecord(const LiveRecord& rec, const uint8_t* payload,
                         size_t len, Telemetry& t);

    // Formatea un código de 2 bytes a texto ISO 15031-6 (p. ej. "P0123").
    String formatDtc(uint16_t code);

    // Descripción en español de un código ya formateado ("" si no está en tabla).
    String describeDtc(const String& pcode);

    // Nombre corto de una señal (para logs/depuración).
    const char* signalName(Signal s);
}
