# Instalación — Pulsar Scanner

Guía completa para **construir, flashear y poner en marcha** el escáner de
diagnóstico K-Line/KWP2000 para la Bajaj Pulsar N160 (FI). Va de los requisitos
y el montaje del adaptador hasta la primera conexión al dashboard y la
calibración del mapa de PIDs.

> ⚠ **Riesgo eléctrico.** Te conectas al bus de diagnóstico de la moto. Un error
> de cableado puede dañar la ECU. Trabaja con la moto apagada, verifica cada
> conexión con multímetro y comparte siempre la masa (GND). Bajo tu propio riesgo.

Documentos relacionados: [`README.md`](README.md) · [`HARDWARE.md`](HARDWARE.md)
· [`PROTOCOL.md`](PROTOCOL.md) · [`STATE_MACHINE.md`](STATE_MACHINE.md)

---

## 1. Prototipo de un vistazo

El scanner es un ESP32 que habla K-Line a la ECU a través de un transceiver
L9637D, y sirve un dashboard web por WiFi. Así se ve el adaptador ensamblado:

![Adaptador K-Line ensamblado](docs/img/adapter.svg)

Y así el dashboard que sirve el propio ESP32 (sin internet):

![Dashboard web](docs/img/dashboard.svg)

---

## 2. Requisitos

### 2.1 Lista de materiales (hardware)

| Cant. | Componente                          | Notas                                   |
|-------|-------------------------------------|-----------------------------------------|
| 1     | ESP32 DevKit (WROOM-32)             | cualquier variante con UART2 (GPIO16/17)|
| 1     | L9637D (SO-8) + breakout/PCB        | transceiver K-Line; alt. MC33199/MC33660|
| 1     | Resistencia 510 Ω                   | pull-up K → VS (RKO, no superar 510 Ω)  |
| 1     | Condensador 1 nF                    | filtro K → GND (opcional, EMI)          |
| 1     | Buck 12 V → 5 V (MP1584 / LM2596)   | solo para alimentar en la moto          |
| 1     | Diodo 1N4007                        | protección de polaridad en VS           |
| 1     | Fusible 1 A + portafusible          | en la toma de 12 V                      |
| 1     | Conector/pigtail del acople de la N160 | según tu moto                        |
| —     | Cable, perfboard/PCB, caja ABS      | montaje y carcasa                       |

### 2.2 Herramientas

- Multímetro (imprescindible para identificar el conector y verificar masas).
- Soldador + estaño.
- Cable USB para flashear/depurar el ESP32.
- Pelacables y crimpadora (para el pigtail de la moto).

### 2.3 Software

- [PlatformIO](https://platformio.org/) (CLI o extensión de VS Code) con el
  framework **Arduino para ESP32**.
- [Python 3](https://www.python.org/) — solo para el emulador de banco y el
  empaquetado del dashboard (`pip install pyserial`).
- Un navegador (el dashboard es una sola página, sin dependencias externas).

> **Pre-flight (marca antes de conectar a la moto):**
> - [ ] BOM completa y soldada en la perfboard.
> - [ ] Pull-up de 510 Ω entre K (pin 6) y VS (pin 7).
> - [ ] Continuidad de GND entre ESP32, L9637D y chasis.
> - [ ] Pines del conector identificados con multímetro (sección 4.1).
> - [ ] Firmware compila y flashea en el banco (sección 5).
> - [ ] Flujo completo validado con el emulador (sección 7).

---

## 3. Montaje del hardware

### 3.1 Esquema de cableado

El L9637D traduce los 12 V / un solo cable del K-Line a los 3.3 V del ESP32 y
maneja el half-duplex. Cablea según este esquema:

![Esquema de cableado ESP32 · L9637D · moto](docs/img/wiring.svg)

Puntos críticos (ver detalle en [`HARDWARE.md`](HARDWARE.md)):

- **Pull-up de 510 Ω entre K (6) y VS (7)** — sin él el bus no marca bien el
  nivel alto en reposo.
- **VCC del L9637D desde el 3V3 del ESP32** — así la salida RX queda en 3.3 V,
  segura para el micro sin divisor.
- **Masa común obligatoria** entre ESP32, L9637D y chasis de la moto.
- **VS (pin 7) va a +12 V** directo del ramal (con fusible 1 A + 1N4007); el
  resto de la lógica se alimenta por el buck 12 V → 5 V.

### 3.2 Alimentación

- En el **banco** basta el USB del ESP32.
- En la **moto**: toma +12 V *después del switch de ignición* → buck 12 V → 5 V →
  pin 5V/VIN del ESP32. VS del L9637D va a esos 12 V con diodo y fusible.

---

## 4. Conexión a la moto

### 4.1 Identificar el conector de diagnóstico

Las Pulsar FI traen un acople sellado (bajo el asiento o tapa lateral, cerca de
la ECU) que expone al menos **K-Line, +12 V y GND**. Identifícalos con el
multímetro, switch en ON y motor apagado:

![Conector de diagnóstico y cómo identificar los pines](docs/img/connector.svg)

> **No te fíes del color del cable.** Verifica contra el diagrama eléctrico del
> manual de servicio antes de conectar VS/12 V, para no meter 12 V donde no va.

### 4.2 Orden recomendado

1. Conecta **GND primero** (masa común).
2. Conecta **K-Line**.
3. Conecta **+12 V** al final, con el fusible puesto.

---

## 5. Compilar y flashear el firmware

Con PlatformIO instalado, desde la raíz del proyecto:

```bash
pio run -t upload          # compila y flashea (el dashboard va embebido)
pio device monitor         # consola serie de depuración (115200 baud)
```

El dashboard está embebido en el firmware (gzip), así que **no hace falta subir
sistema de archivos**. Si editas `index.html`, regénéralo antes:

```bash
python embed_web.py
pio run -t upload
```

Ajustes principales en `config.h`: pines, timings KWP2000, WiFi
(`WIFI_AP_MODE`, SSID/clave) y `LOG_KLINE_HEX` para ver el tráfico en hex.

> **Estado del repositorio.** El árbol de fuentes está completo: núcleo de
> protocolo + cabeceras, `config.h`, `main.cpp`, capa web (`WebInterface.{h,cpp}`,
> `WebContent.h`) y `platformio.ini`. Lo que queda es de mundo real, no
> estructural: confirmar que `pio run` resuelve las librerías de `lib_deps`
> (`esp32async/ESPAsyncWebServer` + `AsyncTCP`) y **calibrar el mapa de PIDs**
> contra la moto (sección 8). Valida el flujo primero con el emulador (sección 7).

---

## 6. Primera conexión al dashboard

Por defecto el ESP32 levanta su propio Access Point:

- **Red WiFi:** `PulsarScanner`
- **Contraseña:** `pulsar160`  *(cámbiala en `config.h`)*
- **Dashboard:** `http://192.168.4.1` o `http://pulsar.local`

Para conectarlo a tu red en el banco, pon `WIFI_AP_MODE` en `false` y rellena las
credenciales STA en `config.h`.

Una vez dentro:

1. **Conectar** → arranca el enlace (LED de estado en parpadeo rápido; ver la
   tabla del LED en [`STATE_MACHINE.md`](STATE_MACHINE.md)).
2. **Datos en vivo** → empieza el polling round-robin (tacómetro y tiles).
3. **Leer fallas** → lista los DTC con descripción en español.
4. **Borrar fallas** → acción destructiva, pide confirmación en un modal.
5. **Barrido de IDs** → herramienta de calibración (sección abajo).

---

## 7. Probar sin la moto (emulador)

Valida todo el flujo en el banco sin la ECU real:

```bash
pip install pyserial
python ecu_emulator.py --port /dev/ttyUSB0   # o COM5 en Windows
```

Conecta un USB-TTL de **3.3 V** directo a GPIO16/17 del ESP32 (sin el L9637D):

```
PC USB-TTL  TX  ->  ESP32 GPIO16 (RX2)
PC USB-TTL  RX  <-  ESP32 GPIO17 (TX2)
PC USB-TTL  GND <-> ESP32 GND      (10400 baud, 8N1)
```

El emulador responde con datos que se mueven solos y dos DTCs de prueba
(**P0123**, **P0030**), para validar estados, dashboard y lectura/borrado.

---

## 8. Calibrar el mapa de PIDs

Bajaj no publica el mapa de memoria de su ECU, así que el bloque de datos en vivo
de `PidCatalog.cpp` es una **plantilla**. Para fijarlo contra tu moto:

1. Conecta y pulsa **"Barrido de IDs"** en el dashboard.
2. Observa el hex de cada Local Identifier (normalmente el `0x01` trae los datos).
3. Mueve el acelerador / deja calentar el motor y mira qué bytes cambian.
4. Ajusta `offset`/`len`/`scale`/`bias` en `REC1_FIELDS` y recompila.

El procedimiento detallado está en [`PROTOCOL.md`](PROTOCOL.md)
(secciones 5 y 6).

---

## 9. Solución de problemas

| Síntoma                                   | Causa probable / acción                                   |
|-------------------------------------------|-----------------------------------------------------------|
| "Sin respuesta de la ECU en el arranque"  | Pull-up de 510 Ω ausente/mal; K-Line no conectada; GND no compartida. Prueba `InitMethod::FIVE_BAUD`. |
| Engancha pero los valores son absurdos    | Mapa de PIDs sin calibrar → usa el Barrido de IDs (sección 8). |
| Se cae a `ERROR`/`BUS_FAULT` repetido     | Keep-alive perdido: revisa contacto del K-Line y la masa. RESET para salir de BUS_FAULT. |
| Checksums malos en el log                 | Niveles/ruido en el bus; añade el condensador de 1 nF en K→GND. |
| No aparece el WiFi `PulsarScanner`        | El firmware no arrancó: revisa la consola serie a 115200. |
| El dashboard carga pero no llegan datos   | WebSocket caído (`WS: reconectando…`): revisa la red/AP.  |
| Nada por USB en el monitor                | Baud incorrecto (usa 115200) o driver USB-serie faltante. |

Activa `LOG_KLINE_HEX` en `config.h` para ver TX/RX en hex y depurar el
enlace byte a byte.

---

## 10. Seguridad y descargo

- **Borrar DTCs no repara nada**: si la causa sigue, el código volverá.
  Diagnostica primero.
- Verifica el cableado con multímetro antes de aplicar 12 V.
- Comparte siempre GND entre el scanner y la moto.
- Este proyecto no está afiliado a Bajaj. Úsalo bajo tu propio riesgo.
