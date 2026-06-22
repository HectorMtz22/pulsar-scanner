// =============================================================================
//  WebInterface.cpp
// =============================================================================
#include "WebInterface.h"
#include "WebContent.h"     // INDEX_HTML_GZ / INDEX_HTML_GZ_LEN (autogenerado)

static constexpr uint32_t TELEM_PERIOD = 120;   // ms entre push de telemetría

// Escapa una cadena para meterla en un literal JSON.
static String jsonEscape(const String& in) {
    String o;
    o.reserve(in.length() + 8);
    for (size_t i = 0; i < in.length(); i++) {
        char c = in[i];
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if ((uint8_t)c < 0x20)  o += ' ';
        else                         o += c;
    }
    return o;
}

// -----------------------------------------------------------------------------
//  begin
// -----------------------------------------------------------------------------
void WebInterface::begin(ScannerFSM& fsm) {
    _fsm = &fsm;

    // Dashboard embebido (servido gzip).
    _server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
        AsyncWebServerResponse* res =
            req->beginResponse_P(200, "text/html", INDEX_HTML_GZ, INDEX_HTML_GZ_LEN);
        res->addHeader("Content-Encoding", "gzip");
        req->send(res);
    });

    _ws.onEvent([this](AsyncWebSocket* s, AsyncWebSocketClient* c, AwsEventType type,
                       void* arg, uint8_t* data, size_t len) {
        onWsEvent(s, c, type, arg, data, len);
    });
    _server.addHandler(&_ws);
    _server.begin();

    // La FSM empuja sus mensajes de log y el barrido de IDs por WebSocket.
    _fsm->onLog([this](const String& m) { pushLog(m); });
    _fsm->onSweep([this](uint8_t lid, const uint8_t* d, size_t n, bool ok) {
        pushSweep(lid, d, n, ok);
    });
}

// -----------------------------------------------------------------------------
//  Eventos del WebSocket
// -----------------------------------------------------------------------------
void WebInterface::onWsEvent(AsyncWebSocket*, AsyncWebSocketClient*, AwsEventType type,
                             void* arg, uint8_t* data, size_t len) {
    if (type == WS_EVT_CONNECT) {
        // Empuja el snapshot completo en el próximo loop() (en el hilo principal,
        // no en el contexto de AsyncTCP).
        _pushSnapshot = true;
    } else if (type == WS_EVT_DATA) {
        AwsFrameInfo* info = (AwsFrameInfo*)arg;
        if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT) {
            String cmd;
            cmd.reserve(len + 1);
            for (size_t i = 0; i < len; i++) cmd += (char)data[i];
            handleCommand(cmd);
        }
    }
}

void WebInterface::handleCommand(const String& cmd) {
    if      (cmd == "connect")    _fsm->postEvent(Event::CONNECT);
    else if (cmd == "live")       _fsm->postEvent(Event::ENTER_LIVE);
    else if (cmd == "pause")      _fsm->postEvent(Event::PAUSE_LIVE);
    else if (cmd == "readdtc")    _fsm->postEvent(Event::READ_DTC);
    else if (cmd == "cleardtc")   _fsm->postEvent(Event::CLEAR_DTC);
    else if (cmd == "sweep")      _fsm->postEvent(Event::START_SWEEP);
    else if (cmd == "disconnect") _fsm->postEvent(Event::DISCONNECT);
    else if (cmd == "reset")      _fsm->postEvent(Event::RESET);
}

// -----------------------------------------------------------------------------
//  loop: limpieza + push por cambio / periódico
// -----------------------------------------------------------------------------
void WebInterface::loop() {
    _ws.cleanupClients();
    if (_ws.count() == 0) { _lastState = nullptr; return; }   // nadie escuchando

    if (_pushSnapshot) {
        _pushSnapshot = false;
        pushState();
        pushDtcs();
        pushTelem();
        _lastState   = _fsm->stateName();
        _lastRetries = _fsm->retryCount();
    }

    // Cambio de estado / reintentos.
    const char* st = _fsm->stateName();
    uint8_t     rt = _fsm->retryCount();
    if (st != _lastState || rt != _lastRetries) {
        pushState();
        _lastState   = st;
        _lastRetries = rt;
    }

    // Cambio en la lista de DTCs (firma simple).
    uint32_t sig = (uint32_t)_fsm->telemetry().dtcs.size();
    for (const Dtc& d : _fsm->telemetry().dtcs) sig = sig * 131u + d.code;
    if (sig != _lastDtcSig) { pushDtcs(); _lastDtcSig = sig; }

    // Telemetría periódica.
    uint32_t now = millis();
    if (now - _tTelem >= TELEM_PERIOD) { _tTelem = now; pushTelem(); }
}

// -----------------------------------------------------------------------------
//  Builders de mensajes
// -----------------------------------------------------------------------------
void WebInterface::pushState() {
    String err = jsonEscape(_fsm->errorText());
    char buf[256];
    snprintf(buf, sizeof(buf),
        "{\"type\":\"state\",\"state\":\"%s\",\"retries\":%u,\"err\":\"%s\"}",
        _fsm->stateName(), (unsigned)_fsm->retryCount(), err.c_str());
    _ws.textAll(buf);
}

void WebInterface::pushTelem() {
    const Telemetry& t = _fsm->telemetry();
    int gear = t.has(Signal::GEAR) ? (int)t.get(Signal::GEAR) : -1;

    // ecu_id saneado para el literal JSON.
    char ecu[48];
    {
        const char* s = t.ecu_id.c_str();
        size_t j = 0;
        for (size_t i = 0; s[i] && j < sizeof(ecu) - 1; i++) {
            char c = s[i];
            ecu[j++] = (c == '"' || c == '\\' || (uint8_t)c < 0x20) ? '.' : c;
        }
        ecu[j] = 0;
    }

    char buf[360];
    snprintf(buf, sizeof(buf),
        "{\"type\":\"telem\",\"rpm\":%.0f,\"speed\":%.0f,\"inj\":%.2f,\"gear\":%d,"
        "\"tps\":%.1f,\"ect\":%.1f,\"iat\":%.1f,\"map\":%.1f,\"batt\":%.2f,"
        "\"lambda\":%.0f,\"ign\":%.1f,\"tilt\":%.1f,\"rtt\":%lu,\"frames\":%lu,\"ecu\":\"%s\"}",
        t.get(Signal::RPM), t.get(Signal::SPEED), t.get(Signal::INJ_PW), gear,
        t.get(Signal::TPS), t.get(Signal::ECT), t.get(Signal::IAT), t.get(Signal::MAP),
        t.get(Signal::BATT), t.get(Signal::LAMBDA), t.get(Signal::IGN_ADV), t.get(Signal::TILT),
        (unsigned long)t.round_trip_us, (unsigned long)t.frame_count, ecu);
    _ws.textAll(buf);
}

void WebInterface::pushDtcs() {
    String j = "{\"type\":\"dtcs\",\"list\":[";
    const std::vector<Dtc>& list = _fsm->telemetry().dtcs;
    for (size_t i = 0; i < list.size(); i++) {
        const Dtc& d = list[i];
        if (i) j += ',';
        j += "{\"code\":\"";   j += jsonEscape(d.label);
        j += "\",\"desc\":\""; j += jsonEscape(d.desc);
        j += "\",\"status\":"; j += String((unsigned)d.status);
        j += ",\"raw\":";      j += String((unsigned)d.code);
        j += '}';
    }
    j += "]}";
    _ws.textAll(j);
}

void WebInterface::pushLog(const String& msg) {
    String j = "{\"type\":\"log\",\"msg\":\"";
    j += jsonEscape(msg);
    j += "\"}";
    _ws.textAll(j);
}

void WebInterface::pushSweep(uint8_t lid, const uint8_t* data, size_t len, bool ok) {
    // Eco por Serial (depuración sin teléfono).
    if (ok) {
        Serial.printf("[SWEEP] 0x%02X:", lid);
        for (size_t i = 0; i < len; i++) Serial.printf(" %02X", data[i]);
        Serial.println();
    } else {
        Serial.printf("[SWEEP] 0x%02X: sin respuesta\n", lid);
    }

    String hex;
    if (ok) {
        char b[4];
        for (size_t i = 0; i < len; i++) {
            snprintf(b, sizeof(b), "%02X", data[i]);
            if (i) hex += ' ';
            hex += b;
        }
    }
    String j = "{\"type\":\"sweep\",\"lid\":";
    j += String((unsigned)lid);
    j += ",\"hex\":\"";
    j += hex;
    j += "\",\"ok\":";
    j += (ok ? "true" : "false");
    j += "}";
    _ws.textAll(j);
}
