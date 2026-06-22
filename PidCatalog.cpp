// =============================================================================
//  PidCatalog.cpp  —  Datos específicos de la moto
// =============================================================================
#include "PidCatalog.h"

namespace catalog {

// -----------------------------------------------------------------------------
//  PERFIL DE LA MOTO — Bajaj Pulsar N160 (FI, ECU Delphi MT05)
// -----------------------------------------------------------------------------
//  Arranque: la mayoría de las FI de Bajaj responden a fast init ISO 14230.
//  Si tu moto no engancha con FAST, cambia a FIVE_BAUD (algunas calibraciones
//  más viejas lo usan). Direcciones físicas target=0x11 / source=0xF1 son las
//  más comunes; verifícalas con el log si hace falta.
static const BikeProfile PROFILE = {
    /* name           */ "Bajaj Pulsar N160",
    /* init           */ InitMethod::FAST,
    /* five_baud_addr */ 0x33,
    /* use_addr_bytes */ true,
    /* target_addr    */ 0x11,
    /* source_addr    */ 0xF1,
    /* functional     */ false,
    /* diag_session   */ 0x81,   // StartDiagnosticSession "default"; 0 para omitir
};

const BikeProfile& bike() { return PROFILE; }

// -----------------------------------------------------------------------------
//  BLOQUE DE DATOS EN VIVO  (Local Identifier 0x01)
// -----------------------------------------------------------------------------
//  ⚠ PLANTILLA — calibrar contra la moto real (ver nota en el header).
//
//  Layout asumido del payload de la respuesta 0x61 0x01 <payload...>:
//
//    off  len  señal      crudo->ingeniería            típico
//    ---  ---  ---------  ---------------------------  -----------------
//     0    2   RPM        crudo * 0.25                 ralentí ~1400 rpm
//     2    1   TPS        crudo * 0.4706 (0..255→0..120) 0% cerrado
//     3    1   ECT        crudo - 40                   °C
//     4    1   IAT        crudo - 40                   °C
//     5    1   MAP        crudo * 0.5                  kPa
//     6    1   BATT       crudo * 0.0775               V (≈ /12.9)
//     7    1   IGN_ADV    crudo - 64                   ° (firma con bias)
//     8    2   INJ_PW     crudo * 0.004                ms
//    10    1   LAMBDA     crudo * 4.9                  mV (0..255→0..1250)
//    11    1   GEAR       crudo (0=N)                  -
//    12    1   SPEED      crudo * 1.0                  km/h
//    13    1   TILT       crudo - 90                   °
//
static const PidField REC1_FIELDS[] = {
    { Signal::RPM,      0, 2, true,  0.25f,    0.0f,  "RPM",         "rpm"  },
    { Signal::TPS,      2, 1, false, 0.4706f,  0.0f,  "Acelerador",  "%"    },
    { Signal::ECT,      3, 1, false, 1.0f,    -40.0f, "Temp. motor", "°C"   },
    { Signal::IAT,      4, 1, false, 1.0f,    -40.0f, "Temp. aire",  "°C"   },
    { Signal::MAP,      5, 1, false, 0.5f,     0.0f,  "MAP",         "kPa"  },
    { Signal::BATT,     6, 1, false, 0.0775f,  0.0f,  "Batería",     "V"    },
    { Signal::IGN_ADV,  7, 1, false, 1.0f,    -64.0f, "Avance enc.", "°"    },
    { Signal::INJ_PW,   8, 2, true,  0.004f,   0.0f,  "Pulso iny.",  "ms"   },
    { Signal::LAMBDA,  10, 1, false, 4.9f,     0.0f,  "Sonda O2",    "mV"   },
    { Signal::GEAR,    11, 1, false, 1.0f,     0.0f,  "Marcha",      ""     },
    { Signal::SPEED,   12, 1, false, 1.0f,     0.0f,  "Velocidad",   "km/h" },
    { Signal::TILT,    13, 1, false, 1.0f,    -90.0f, "Inclinación", "°"    },
};

// -----------------------------------------------------------------------------
//  BLOQUE DE RALENTÍ / CONTROL  (Local Identifier 0x02) — opcional
// -----------------------------------------------------------------------------
static const PidField REC2_FIELDS[] = {
    { Signal::IDLE_TGT, 0, 2, true, 0.25f, 0.0f, "Ralentí obj.", "rpm" },
};

static const LiveRecord RECORDS[] = {
    { 0x01, "Datos del motor",   REC1_FIELDS, (uint8_t)(sizeof(REC1_FIELDS)/sizeof(PidField)) },
    { 0x02, "Control de ralentí", REC2_FIELDS, (uint8_t)(sizeof(REC2_FIELDS)/sizeof(PidField)) },
};

const LiveRecord* liveRecords(uint8_t& count) {
    count = sizeof(RECORDS) / sizeof(LiveRecord);
    return RECORDS;
}

// -----------------------------------------------------------------------------
//  Decodificación de un bloque
// -----------------------------------------------------------------------------
uint8_t decodeRecord(const LiveRecord& rec, const uint8_t* payload,
                     size_t len, Telemetry& t) {
    uint8_t applied = 0;
    for (uint8_t i = 0; i < rec.field_count; i++) {
        const PidField& f = rec.fields[i];
        if (f.offset + f.len > len) continue;          // payload más corto de lo esperado

        uint32_t raw = 0;
        if (f.len == 1) {
            raw = payload[f.offset];
        } else { // 2 bytes
            if (f.big_endian)
                raw = ((uint32_t)payload[f.offset] << 8) | payload[f.offset + 1];
            else
                raw = ((uint32_t)payload[f.offset + 1] << 8) | payload[f.offset];
        }
        float value = (float)raw * f.scale + f.bias;
        t.set(f.sig, value);
        applied++;
    }
    t.derive();
    return applied;
}

// -----------------------------------------------------------------------------
//  DTCs — formato ISO 15031-6
// -----------------------------------------------------------------------------
String formatDtc(uint16_t code) {
    uint8_t b0 = (code >> 8) & 0xFF;
    uint8_t b1 = code & 0xFF;
    const char letters[] = { 'P', 'C', 'B', 'U' };
    char letter = letters[(b0 >> 6) & 0x03];
    uint8_t d1 = (b0 >> 4) & 0x03;
    uint8_t d2 =  b0       & 0x0F;
    uint8_t d3 = (b1 >> 4) & 0x0F;
    uint8_t d4 =  b1       & 0x0F;
    char buf[8];
    snprintf(buf, sizeof(buf), "%c%X%X%X%X", letter, d1, d2, d3, d4);
    return String(buf);
}

// Tabla de descripciones de los DTCs más comunes en FI de moto. La cobertura
// no pretende ser exhaustiva: cubre los sensores/actuadores que sí leemos.
struct DtcDesc { const char* code; const char* desc; };
static const DtcDesc DTC_TABLE[] = {
    { "P0030", "Calefactor sonda O2: circuito" },
    { "P0107", "Sensor MAP: voltaje bajo" },
    { "P0108", "Sensor MAP: voltaje alto" },
    { "P0112", "Sensor IAT: voltaje bajo" },
    { "P0113", "Sensor IAT: voltaje alto" },
    { "P0117", "Sensor temp. motor: voltaje bajo" },
    { "P0118", "Sensor temp. motor: voltaje alto" },
    { "P0122", "Sensor TPS: voltaje bajo" },
    { "P0123", "Sensor TPS: voltaje alto" },
    { "P0130", "Sonda O2: circuito" },
    { "P0134", "Sonda O2: sin actividad" },
    { "P0201", "Inyector: circuito abierto" },
    { "P0230", "Bomba de combustible: circuito del relé" },
    { "P0261", "Inyector: voltaje bajo" },
    { "P0262", "Inyector: voltaje alto" },
    { "P0335", "Sensor de cigüeñal (CKP): circuito" },
    { "P0336", "Sensor de cigüeñal (CKP): rango/desempeño" },
    { "P0351", "Bobina de encendido: circuito primario" },
    { "P0480", "Ventilador de enfriamiento: circuito" },
    { "P0505", "Control de ralentí (IAC): sistema" },
    { "P0560", "Voltaje del sistema (batería)" },
    { "P1614", "Sensor de inclinación/caída" },
    { "P1693", "Lámpara MIL: circuito" },
};

String describeDtc(const String& pcode) {
    for (const auto& e : DTC_TABLE) {
        if (pcode.equals(e.code)) return String(e.desc);
    }
    return String("");
}

// -----------------------------------------------------------------------------
//  Nombres de señales
// -----------------------------------------------------------------------------
const char* signalName(Signal s) {
    switch (s) {
        case Signal::RPM:      return "RPM";
        case Signal::TPS:      return "TPS";
        case Signal::MAP:      return "MAP";
        case Signal::IAT:      return "IAT";
        case Signal::ECT:      return "ECT";
        case Signal::BATT:     return "BATT";
        case Signal::SPEED:    return "SPEED";
        case Signal::GEAR:     return "GEAR";
        case Signal::INJ_PW:   return "INJ_PW";
        case Signal::IGN_ADV:  return "IGN_ADV";
        case Signal::LAMBDA:   return "LAMBDA";
        case Signal::IDLE_TGT: return "IDLE_TGT";
        case Signal::TILT:     return "TILT";
        default:               return "?";
    }
}

} // namespace catalog
