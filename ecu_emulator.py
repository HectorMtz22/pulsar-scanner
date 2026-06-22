#!/usr/bin/env python3
# =============================================================================
#  ecu_emulator.py  —  Emulador de ECU KWP2000 para banco de pruebas
# -----------------------------------------------------------------------------
#  Simula la ECU de la Pulsar para poder desarrollar y probar el scanner SIN la
#  moto. Habla el mismo protocolo (ISO 14230) que el firmware: arranque, sesión,
#  datos en vivo (con valores que se mueven solos), DTCs, borrado y tester
#  present.
#
#  CABLEADO PARA BANCO (lógica TTL 3.3 V, sin el L9637D):
#       PC USB-TTL  TX  ->  ESP32 GPIO16 (RX2)
#       PC USB-TTL  RX  <-  ESP32 GPIO17 (TX2)
#       PC USB-TTL  GND <-> ESP32 GND
#       10400 baudios, 8N1
#
#  IMPORTANTE — eco: en un K-Line real (un solo cable) lo que el scanner
#  transmite se le refleja en su propio RX. En el banco son dos cables, así que
#  este emulador re-emite (eco) cada byte que recibe antes de responder, para
#  que el firmware vea exactamente el mismo comportamiento half-duplex y corra
#  sin modificarse.
#
#  NOTA: el pulso físico de arranque (25/25 ms o los 5 baudios) no se observa
#  en un UART normal; el emulador simplemente espera la trama StartCommunication
#  (0x81) y contesta. Para banco, deja el perfil en InitMethod::FAST.
#
#  Uso:
#       pip install pyserial
#       python ecu_emulator.py --port /dev/ttyUSB0
#       python ecu_emulator.py --port COM5
# =============================================================================
import argparse, time, math, threading, sys

try:
    import serial
except ImportError:
    print("Falta pyserial:  pip install pyserial", file=sys.stderr)
    sys.exit(1)

# Direcciones del perfil (deben coincidir con PidCatalog.cpp).
ECU_ADDR    = 0x11
TESTER_ADDR = 0xF1
KB1, KB2    = 0xEF, 0x8F        # key bytes que devolvemos en StartCommunication


# -----------------------------------------------------------------------------
#  Estado simulado del motor (se actualiza en un hilo aparte)
# -----------------------------------------------------------------------------
class EngineSim:
    def __init__(self):
        self.t0 = time.time()
        self.dtcs = [(0x0123, 0x60), (0x0030, 0x60)]   # P0123 (TPS alto), P0030

    def snapshot(self):
        t = time.time() - self.t0
        # RPM: ralentí ~1400 con "blips" de acelerador
        rpm = 1400 + 1200 * max(0.0, math.sin(t * 0.6)) + 300 * math.sin(t * 7)
        tps = max(0.0, 90 * max(0.0, math.sin(t * 0.6)) ** 2)
        ect = min(98.0, 30 + t * 1.5)          # calienta hasta ~98°C
        iat = 32.0 + 3 * math.sin(t * 0.2)
        mapk = 30 + (rpm / 9000) * 65          # MAP sube con rpm
        batt = 13.9 + 0.4 * math.sin(t * 2)    # alternador
        ign = 10 + (rpm / 9000) * 25
        inj = 2.0 + (tps / 100) * 6
        lam = 450 + 300 * math.sin(t * 4)
        gear = min(6, 1 + int(t / 8) % 6) if rpm > 1500 else 0
        spd = 0 if gear == 0 else gear * 18 + 5 * math.sin(t)
        tilt = 2.0 * math.sin(t * 0.5)
        idle = 1400
        return dict(rpm=rpm, tps=tps, ect=ect, iat=iat, mapk=mapk, batt=batt,
                    ign=ign, inj=inj, lam=lam, gear=gear, spd=spd, tilt=tilt, idle=idle)

    # --- bytes del bloque 0x01 (mismo layout que REC1_FIELDS) ---
    def record_01(self):
        s = self.snapshot()
        b = bytearray(14)
        rpm_raw = int(s["rpm"] / 0.25)
        b[0] = (rpm_raw >> 8) & 0xFF
        b[1] = rpm_raw & 0xFF
        b[2] = clamp(int(s["tps"] / 0.4706))
        b[3] = clamp(int(s["ect"] + 40))
        b[4] = clamp(int(s["iat"] + 40))
        b[5] = clamp(int(s["mapk"] / 0.5))
        b[6] = clamp(int(s["batt"] / 0.0775))
        b[7] = clamp(int(s["ign"] + 64))
        inj_raw = int(s["inj"] / 0.004)
        b[8] = (inj_raw >> 8) & 0xFF
        b[9] = inj_raw & 0xFF
        b[10] = clamp(int(s["lam"] / 4.9))
        b[11] = clamp(int(s["gear"]))
        b[12] = clamp(int(s["spd"]))
        b[13] = clamp(int(s["tilt"] + 90))
        return bytes(b)

    # --- bytes del bloque 0x02 (ralentí objetivo) ---
    def record_02(self):
        s = self.snapshot()
        idle_raw = int(s["idle"] / 0.25)
        return bytes([(idle_raw >> 8) & 0xFF, idle_raw & 0xFF])


def clamp(v, lo=0, hi=255):
    return max(lo, min(hi, v))


def checksum(data: bytes) -> int:
    return sum(data) & 0xFF


def build_frame(service: bytes, target: int, source: int) -> bytes:
    """Misma gramática ISO 14230 que el firmware (direccionamiento físico)."""
    n = len(service)
    if n <= 63:
        hdr = bytes([0x80 | n, target, source])    # 0b10xxxxxx = físico con longitud
    else:
        hdr = bytes([0x80, target, source, n])
    body = hdr + service
    return body + bytes([checksum(body)])


# -----------------------------------------------------------------------------
#  Parser de tramas entrantes
# -----------------------------------------------------------------------------
def parse_frame(buf: bytes):
    """Devuelve (service_bytes, consumido) o (None, 0) si aún no está completa."""
    if len(buf) < 2:
        return None, 0
    fmt = buf[0]
    addr_mode = (fmt >> 6) & 0x03
    has_addr = addr_mode in (0b10, 0b11)
    idx = 1
    if has_addr:
        if len(buf) < 3:
            return None, 0
        idx = 3
    data_len = fmt & 0x3F
    if data_len == 0:
        if len(buf) <= idx:
            return None, 0
        data_len = buf[idx]
        idx += 1
    total = idx + data_len + 1   # + checksum
    if len(buf) < total:
        return None, 0
    service = buf[idx:idx + data_len]
    # (no validamos el checksum entrante; el firmware ya lo hace en su lado)
    return bytes(service), total


# -----------------------------------------------------------------------------
#  Lógica de respuesta a cada servicio
# -----------------------------------------------------------------------------
def handle_service(service: bytes, eng: EngineSim):
    if not service:
        return None
    sid = service[0]

    if sid == 0x81:                                   # StartCommunication
        return bytes([0xC1, KB1, KB2])
    if sid == 0x82:                                   # StopCommunication
        return bytes([0xC2])
    if sid == 0x10:                                   # StartDiagnosticSession
        return bytes([0x50, service[1] if len(service) > 1 else 0x81])
    if sid == 0x3E:                                   # TesterPresent
        return bytes([0x7E])
    if sid == 0x1A:                                   # ReadEcuIdentification
        opt = service[1] if len(service) > 1 else 0x80
        return bytes([0x5A, opt]) + b"MT05-N160"
    if sid == 0x21:                                   # ReadDataByLocalIdentifier
        lid = service[1] if len(service) > 1 else 0
        if lid == 0x01:
            return bytes([0x61, 0x01]) + eng.record_01()
        if lid == 0x02:
            return bytes([0x61, 0x02]) + eng.record_02()
        # LID desconocido -> respuesta negativa (requestOutOfRange)
        return bytes([0x7F, 0x21, 0x31])
    if sid == 0x18:                                   # ReadDTCByStatus
        body = bytes([0x58, len(eng.dtcs)])
        for code, status in eng.dtcs:
            body += bytes([(code >> 8) & 0xFF, code & 0xFF, status])
        return body
    if sid == 0x14:                                   # ClearDiagnosticInformation
        eng.dtcs = []
        return bytes([0x54])

    # Servicio no soportado.
    return bytes([0x7F, sid, 0x11])


# -----------------------------------------------------------------------------
#  Bucle principal
# -----------------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser(description="Emulador de ECU KWP2000 (Pulsar N160)")
    ap.add_argument("--port", required=True, help="puerto serie (ej. /dev/ttyUSB0 o COM5)")
    ap.add_argument("--baud", type=int, default=10400)
    ap.add_argument("--no-echo", action="store_true",
                    help="no re-emitir el eco (si tu adaptador ya lo hace en HW)")
    args = ap.parse_args()

    ser = serial.Serial(args.port, args.baud, timeout=0.01)
    eng = EngineSim()
    print(f"[ECU] emulando Pulsar N160 en {args.port} @ {args.baud} 8N1")
    print(f"[ECU] DTCs precargados: P0123, P0030   (servicio 0x14 los borra)")

    buf = bytearray()
    while True:
        chunk = ser.read(64)
        if chunk:
            # Eco half-duplex: devolvemos lo recibido para imitar el K-Line.
            if not args.no_echo:
                ser.write(chunk)
                ser.flush()
            buf += chunk

            while True:
                service, used = parse_frame(bytes(buf))
                if service is None:
                    break
                del buf[:used]
                resp = handle_service(service, eng)
                if resp is not None:
                    frame = build_frame(resp, target=TESTER_ADDR, source=ECU_ADDR)
                    time.sleep(0.03)          # P2: pausa request->response
                    ser.write(frame)
                    ser.flush()
                    print(f"[ECU] req SID 0x{service[0]:02X} -> resp {resp[:1].hex().upper()} "
                          f"({len(frame)} B)")
        else:
            time.sleep(0.002)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\n[ECU] detenido")
