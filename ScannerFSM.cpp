// =============================================================================
//  ScannerFSM.cpp
// =============================================================================
#include "ScannerFSM.h"

// -----------------------------------------------------------------------------
//  Utilidades
// -----------------------------------------------------------------------------
static const char* STATE_NAMES[] = {
    "BOOT", "IDLE", "LINK_INIT", "START_SESSION", "READ_ECU_INFO",
    "CONNECTED", "LIVE", "READ_DTC", "CLEAR_DTC", "RAW_SWEEP",
    "ERROR", "BUS_FAULT", "DISCONNECTING"
};

const char* ScannerFSM::stateName() const {
    return STATE_NAMES[(uint8_t)_state];
}

void ScannerFSM::log(const String& m) {
    Serial.printf("[FSM ] %s\n", m.c_str());
    if (_logCb) _logCb(m);
}

void ScannerFSM::transition(ScannerState s) {
    if (s == _state) return;
    log(String("estado: ") + STATE_NAMES[(uint8_t)_state] + " -> " + STATE_NAMES[(uint8_t)s]);
    _state  = s;
    _tEnter = millis();
}

Event ScannerFSM::takeEvent() {
    Event e = _pending;
    _pending = Event::NONE;
    return e;
}

void ScannerFSM::postEvent(Event e) { _pending = e; }

// -----------------------------------------------------------------------------
//  begin
// -----------------------------------------------------------------------------
void ScannerFSM::begin() {
    pinMode(pins::LED_STAT, OUTPUT);
    _kwp.begin();
    transition(ScannerState::IDLE);
    log("scanner listo en IDLE");
}

// -----------------------------------------------------------------------------
//  LED de estado: cada estado tiene su propio "latido"
// -----------------------------------------------------------------------------
void ScannerFSM::updateLed() {
    uint32_t now = millis();
    bool on = false;
    switch (_state) {
        case ScannerState::IDLE:          on = (now / 1000) % 2;          break; // parpadeo lento
        case ScannerState::LINK_INIT:
        case ScannerState::START_SESSION:
        case ScannerState::READ_ECU_INFO: on = (now / 100) % 2;           break; // rápido
        case ScannerState::CONNECTED:     on = true;                      break; // fijo
        case ScannerState::LIVE:          on = (now / 250) % 2;           break; // medio
        case ScannerState::ERROR:         on = (now / 150) % 2;           break;
        case ScannerState::BUS_FAULT:     on = (now / 1500) % 2;          break; // muy lento
        default:                          on = (now / 400) % 2;           break;
    }
    digitalWrite(pins::LED_STAT, on);
}

// -----------------------------------------------------------------------------
//  tick: despacha según estado
// -----------------------------------------------------------------------------
void ScannerFSM::tick() {
    updateLed();
    Event ev = takeEvent();

    // --- Eventos globales que aplican casi en cualquier estado ---
    if (ev == Event::DISCONNECT &&
        _state != ScannerState::IDLE && _state != ScannerState::BOOT) {
        transition(ScannerState::DISCONNECTING);
        return;
    }
    if (ev == Event::RESET && _state == ScannerState::BUS_FAULT) {
        _initRetry = 0;
        _err = "";
        transition(ScannerState::IDLE);
        return;
    }

    switch (_state) {
        // ---------------------------------------------------------------
        case ScannerState::BOOT:
            transition(ScannerState::IDLE);
            break;

        // ---------------------------------------------------------------
        case ScannerState::IDLE:
            if (ev == Event::CONNECT) {
                _initRetry = 0;
                transition(ScannerState::LINK_INIT);
            }
            break;

        // ---------------------------------------------------------------
        case ScannerState::LINK_INIT:     doLinkInit();      break;
        case ScannerState::START_SESSION: doStartSession();  break;
        case ScannerState::READ_ECU_INFO: doReadEcuInfo();   break;

        // ---------------------------------------------------------------
        case ScannerState::CONNECTED:
            // En reposo: aceptar órdenes y mantener viva la sesión.
            if      (ev == Event::ENTER_LIVE)  transition(ScannerState::LIVE);
            else if (ev == Event::READ_DTC)  { _returnTo = ScannerState::CONNECTED; transition(ScannerState::READ_DTC); }
            else if (ev == Event::CLEAR_DTC) { _returnTo = ScannerState::CONNECTED; transition(ScannerState::CLEAR_DTC); }
            else if (ev == Event::START_SWEEP){ _returnTo = ScannerState::CONNECTED; _sweepLid = 0; transition(ScannerState::RAW_SWEEP); }
            else doConnectedIdle();
            break;

        // ---------------------------------------------------------------
        case ScannerState::LIVE:
            if      (ev == Event::PAUSE_LIVE)  transition(ScannerState::CONNECTED);
            else if (ev == Event::READ_DTC)  { _returnTo = ScannerState::LIVE; transition(ScannerState::READ_DTC); }
            else if (ev == Event::CLEAR_DTC) { _returnTo = ScannerState::LIVE; transition(ScannerState::CLEAR_DTC); }
            else if (ev == Event::START_SWEEP){ _returnTo = ScannerState::LIVE; _sweepLid = 0; transition(ScannerState::RAW_SWEEP); }
            else doLivePoll();
            break;

        // ---------------------------------------------------------------
        case ScannerState::READ_DTC:   doReadDtc();     break;
        case ScannerState::CLEAR_DTC:  doClearDtc();    break;
        case ScannerState::RAW_SWEEP:  doRawSweep();    break;
        case ScannerState::ERROR:      doError();       break;

        // ---------------------------------------------------------------
        case ScannerState::BUS_FAULT:
            // Estado terminal hasta RESET (manejado arriba). No hace nada más.
            break;

        // ---------------------------------------------------------------
        case ScannerState::DISCONNECTING: doDisconnect(); break;

        default: break;
    }
}

// -----------------------------------------------------------------------------
//  LINK_INIT — arranca el enlace según el método del perfil
// -----------------------------------------------------------------------------
void ScannerFSM::doLinkInit() {
    const BikeProfile& p = catalog::bike();
    log(String("arrancando enlace (") +
        (p.init == InitMethod::FAST ? "fast init" : "5 baudios") +
        "), intento " + String(_initRetry + 1));

    bool ok = false;
    if (p.init == InitMethod::FAST) {
        ok = _kwp.startCommunication();          // pulso + StartCommunication
    } else {
        ok = _kwp.fiveBaudConnect();
    }

    if (ok) {
        _reqFails = 0;
        _tKeepAlive = millis();
        transition(ScannerState::START_SESSION);
    } else {
        _initRetry++;
        _err = "Sin respuesta de la ECU en el arranque";
        transition(ScannerState::ERROR);
    }
}

// -----------------------------------------------------------------------------
//  START_SESSION
// -----------------------------------------------------------------------------
void ScannerFSM::doStartSession() {
    const BikeProfile& p = catalog::bike();
    if (_kwp.startDiagnosticSession(p.diag_session)) {
        _tKeepAlive = millis();
        transition(ScannerState::READ_ECU_INFO);
    } else {
        _err = "StartDiagnosticSession rechazado";
        _initRetry++;
        transition(ScannerState::ERROR);
    }
}

// -----------------------------------------------------------------------------
//  READ_ECU_INFO — identificación de la ECU (una vez)
// -----------------------------------------------------------------------------
void ScannerFSM::doReadEcuInfo() {
    // 0x1A 0x80: identificación general (algunas ECUs usan 0x91/0x9B).
    KwpResponse r = _kwp.readEcuId(0x80);
    if (r.ok()) {
        String id;
        for (size_t i = 1; i < r.len; i++) {        // data[0] = opción ecoada
            char c = (char)r.data[i];
            id += (c >= 32 && c < 127) ? c : '.';
        }
        _t.ecu_id = id;
        log("ECU id: " + id);
    } else {
        log("identificación no disponible (se continúa igual)");
    }
    _tKeepAlive = millis();
    transition(ScannerState::CONNECTED);
}

// -----------------------------------------------------------------------------
//  CONNECTED — reposo con keep-alive
// -----------------------------------------------------------------------------
bool ScannerFSM::keepAliveIfDue() {
    if (millis() - _tKeepAlive < timing::KEEP_ALIVE) return true;
    bool ok = _kwp.testerPresent(true);
    _tKeepAlive = millis();
    if (!ok) {
        if (++_reqFails >= 3) {
            _err = "Se perdió el keep-alive con la ECU";
            transition(ScannerState::ERROR);
            return false;
        }
    } else {
        _reqFails = 0;
    }
    return true;
}

void ScannerFSM::doConnectedIdle() {
    keepAliveIfDue();
}

// -----------------------------------------------------------------------------
//  LIVE — polling round-robin de los bloques de datos
// -----------------------------------------------------------------------------
void ScannerFSM::pollNextRecord() {
    uint8_t count = 0;
    const LiveRecord* recs = catalog::liveRecords(count);
    if (count == 0) return;

    const LiveRecord& rec = recs[_recIdx % count];
    KwpResponse r = _kwp.readLocalId(rec.local_id);

    if (r.ok() && r.sid == 0x61) {
        // data[0] = LID ecoado; el payload real empieza en data[1].
        if (r.len >= 1) {
            catalog::decodeRecord(rec, r.data + 1, r.len - 1, _t);
            _t.last_update_ms = millis();
            _t.round_trip_us  = r.rtt_us;
            _t.frame_count++;
        }
        _reqFails = 0;
        _tKeepAlive = millis();           // un request exitoso ya cuenta como presencia
    } else {
        if (++_reqFails >= 5) {
            _err = "Demasiados fallos de lectura en vivo";
            transition(ScannerState::ERROR);
            return;
        }
    }
    _recIdx++;
}

void ScannerFSM::doLivePoll() {
    if (millis() - _tPoll < (LIVE_POLL_PERIOD / 2)) return;   // ritmo del round-robin
    _tPoll = millis();
    pollNextRecord();
}

// -----------------------------------------------------------------------------
//  READ_DTC
// -----------------------------------------------------------------------------
void ScannerFSM::parseDtcResponse(const KwpResponse& r) {
    _t.dtcs.clear();
    if (r.len < 1) return;
    uint8_t count = r.data[0];               // respuesta 0x58: [count][code_hi][code_lo][status]...
    for (uint8_t i = 0; i < count; i++) {
        size_t base = 1 + (size_t)i * 3;
        if (base + 2 >= r.len) break;
        Dtc d;
        d.code   = ((uint16_t)r.data[base] << 8) | r.data[base + 1];
        d.status = r.data[base + 2];
        d.label  = catalog::formatDtc(d.code);
        d.desc   = catalog::describeDtc(d.label);
        _t.dtcs.push_back(d);
    }
    log(String("DTCs leídos: ") + String(_t.dtcs.size()));
}

void ScannerFSM::doReadDtc() {
    KwpResponse r = _kwp.readDtc();
    if (r.ok() && r.sid == 0x58) {
        parseDtcResponse(r);
    } else if (r.result == KwpResult::NEGATIVE) {
        log(String("lectura de DTC rechazada (NRC 0x") + String(r.nrc, HEX) + ")");
    } else {
        log("lectura de DTC sin respuesta");
    }
    _tKeepAlive = millis();
    transition(_returnTo);
}

// -----------------------------------------------------------------------------
//  CLEAR_DTC  (acción destructiva: la confirma el dashboard antes de postear)
// -----------------------------------------------------------------------------
void ScannerFSM::doClearDtc() {
    KwpResponse r = _kwp.clearDtc();
    if (r.ok() && r.sid == 0x54) {
        _t.dtcs.clear();
        log("DTCs borrados");
        // Releer para confirmar que quedaron limpios.
        KwpResponse r2 = _kwp.readDtc();
        if (r2.ok() && r2.sid == 0x58) parseDtcResponse(r2);
    } else {
        log("no se pudieron borrar los DTC");
    }
    _tKeepAlive = millis();
    transition(_returnTo);
}

// -----------------------------------------------------------------------------
//  RAW_SWEEP — barre Local Identifiers y entrega el hex crudo por callback.
//  Útil para calibrar el mapa de PIDs contra la moto real.
// -----------------------------------------------------------------------------
void ScannerFSM::doRawSweep() {
    if (_sweepLid > _sweepEnd) {
        log("RAW SWEEP terminado");
        transition(_returnTo);
        return;
    }
    KwpResponse r = _kwp.readLocalId(_sweepLid);
    bool ok = r.ok() && r.sid == 0x61;
    if (_sweepCb) {
        if (ok) _sweepCb(_sweepLid, r.data + 1, r.len > 0 ? r.len - 1 : 0, true);
        else    _sweepCb(_sweepLid, nullptr, 0, false);
    }
    _tKeepAlive = millis();
    _sweepLid++;
    delay(timing::P3_MIN);                  // respeta separación entre requests
}

// -----------------------------------------------------------------------------
//  ERROR — reintenta el arranque con backoff; si se agota, BUS_FAULT
// -----------------------------------------------------------------------------
void ScannerFSM::doError() {
    if (_initRetry >= timing::MAX_INIT_RETRY) {
        log("reintentos agotados -> BUS_FAULT");
        transition(ScannerState::BUS_FAULT);
        return;
    }
    // Espera de backoff antes de reintentar.
    if (millis() - _tEnter < timing::RETRY_BACKOFF) return;
    log(String("reintentando arranque (backoff ") + String(timing::RETRY_BACKOFF) + " ms)");
    transition(ScannerState::LINK_INIT);
}

// -----------------------------------------------------------------------------
//  DISCONNECTING — cierra la sesión limpiamente
// -----------------------------------------------------------------------------
void ScannerFSM::doDisconnect() {
    _kwp.stopCommunication();
    log("sesión cerrada (StopCommunication)");
    _reqFails = 0;
    _initRetry = 0;
    transition(ScannerState::IDLE);
}
