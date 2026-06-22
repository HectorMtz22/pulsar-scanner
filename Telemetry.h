// =============================================================================
//  Telemetry.h  —  Modelo de datos en vivo
// -----------------------------------------------------------------------------
//  Contenedor de las señales decodificadas y de los DTCs leídos. Header-only:
//  PidCatalog escribe con set()/derive() y la capa web lee con get()/has().
//  Reconstruido a partir del uso en PidCatalog.cpp y ScannerFSM.cpp.
// =============================================================================
#pragma once
#include <Arduino.h>
#include <vector>

// -----------------------------------------------------------------------------
//  Señales que el scanner conoce. El orden no importa salvo por COUNT, que
//  dimensiona el arreglo de valores; mantener COUNT al final.
// -----------------------------------------------------------------------------
enum class Signal : uint8_t {
    RPM = 0,
    TPS,
    MAP,
    IAT,
    ECT,
    BATT,
    SPEED,
    GEAR,
    INJ_PW,
    IGN_ADV,
    LAMBDA,
    IDLE_TGT,
    TILT,
    COUNT       // <- siempre el último: número de señales
};

// -----------------------------------------------------------------------------
//  Código de falla ya leído de la ECU.
// -----------------------------------------------------------------------------
struct Dtc {
    uint16_t code   = 0;        // 2 bytes crudos (byte0<<8 | byte1)
    uint8_t  status = 0;        // byte de estado
    String   label;             // formateado ISO 15031-6, p. ej. "P0123"
    String   desc;              // descripción en español (si está en la tabla)
};

// -----------------------------------------------------------------------------
//  Estado vivo completo del enlace.
// -----------------------------------------------------------------------------
struct Telemetry {
    // --- Valores de señales (índice = (int)Signal) ---
    float _value[(size_t)Signal::COUNT] = {0};
    bool  _valid[(size_t)Signal::COUNT] = {false};

    // --- Metadatos / identificación ---
    String           ecu_id;                 // texto devuelto por ReadEcuIdentification
    std::vector<Dtc> dtcs;                    // códigos de falla actuales

    uint32_t last_update_ms = 0;             // millis() del último bloque decodificado
    uint32_t round_trip_us  = 0;             // RTT del último intercambio
    uint32_t frame_count    = 0;             // bloques de datos recibidos

    // --- Escritura (desde el decodificador de PidCatalog) ---
    void set(Signal s, float v) {
        size_t i = (size_t)s;
        if (i < (size_t)Signal::COUNT) {
            _value[i] = v;
            _valid[i] = true;
        }
    }

    // --- Lectura (para la capa web) ---
    float get(Signal s) const {
        size_t i = (size_t)s;
        return (i < (size_t)Signal::COUNT) ? _value[i] : 0.0f;
    }
    bool has(Signal s) const {
        size_t i = (size_t)s;
        return (i < (size_t)Signal::COUNT) && _valid[i];
    }

    // --- Derivaciones cruzadas tras decodificar un bloque ---
    //  Punto único para cálculos a partir de varias señales (p. ej. carga del
    //  motor desde MAP/RPM). De momento no hay derivadas; el decodificador la
    //  llama siempre para no tener que tocar el resto del firmware al añadirlas.
    void derive() {
        // (sin derivadas por ahora)
    }
};
