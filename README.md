# Pulsar Scanner

Escáner de diagnóstico **OBD/K-Line para la Bajaj Pulsar N160 (FI)** basado en
**ESP32**. Habla **KWP2000 (ISO 14230)** sobre el K-Line de la moto y expone un
**dashboard web** (tipo tablero de instrumentos) por WiFi: datos en vivo,
lectura/borrado de códigos de falla y una herramienta de calibración.

Todo el firmware es propio y autocontenido. La pieza dependiente de la moto (el
mapa exacto de sensores) está aislada en un solo archivo y se calibra con una
herramienta incluida.

---

## Qué hace

- **Datos en vivo**: RPM, acelerador (TPS), MAP, temperatura de motor y aire,
  batería, avance de encendido, pulso de inyector, sonda O2, marcha, velocidad y
  sensor de inclinación — con tacómetro, gráficas y tiles.
- **Códigos de falla (DTC)**: lectura y borrado, formateados ISO 15031-6 con
  descripciones en español de las fallas FI más comunes.
- **Máquina de estados completa**: arranque, sesión, keep-alive, reintentos con
  backoff y manejo de fallo de bus. Ver `STATE_MACHINE.md`.
- **Barrido de IDs**: descubre el layout real de la ECU para calibrar el mapa de
  PIDs sin documentación oficial.
- **Dashboard offline**: servido por el propio ESP32 (gzip embebido), funciona
  conectado al AP de la moto sin internet.
- **Control físico**: el botón BOOT permite conectar / ver datos / desconectar
  sin el teléfono.
- **Emulador de ECU**: prueba todo en el banco sin la moto.

---

## Estructura

```
scanner/
├── platformio.ini          configuración de compilación (ESP32)
├── README.md
├── INSTALL.md              guía de instalación (con diagramas)
├── HARDWARE.md             transceiver L9637D, cableado, BOM, conector
├── PROTOCOL.md             KWP2000: init, tramas, servicios, PID map
├── STATE_MACHINE.md        todos los estados y transiciones
├── main.cpp                punto de entrada; conecta las capas
├── config.h                pines, timings, WiFi, flags  ← AJUSTES
├── KLineTransport.{h,cpp}  capa física K-Line (half-duplex, arranques)
├── Kwp2000.{h,cpp}         servicios KWP2000 / ISO 14230
├── ScannerFSM.{h,cpp}      máquina de estados del diagnóstico
├── PidCatalog.{h,cpp}      perfil de la moto + PIDs + DTCs  ← CALIBRACIÓN
├── Telemetry.h             modelo de datos en vivo
├── WebInterface.{h,cpp}    servidor web + WebSocket
├── WebContent.h            dashboard embebido (autogenerado)
├── index.html              dashboard (fuente editable)
├── embed_web.py            regenera WebContent.h desde index.html
├── ecu_emulator.py         emulador de ECU para banco de pruebas
└── docs/img/               diagramas del README/INSTALL (SVG)
```

Disposición **plana**: el firmware (`.cpp/.h`) y la config viven en la raíz, no en
`src/`. Por eso `platformio.ini` fija `src_dir = .` para compilar desde ahí.

---

## Compilar y flashear

Requiere [PlatformIO](https://platformio.org/) (CLI o extensión de VS Code).

```bash
# desde la raíz del proyecto
pio run -t upload          # compila y flashea (el dashboard va embebido)
pio device monitor         # consola serie de depuración (115200 baud)
```

No hace falta subir sistema de archivos: el dashboard está embebido en el
firmware. Si editas `index.html`, regénéralo antes:

```bash
python embed_web.py
pio run -t upload
```

---

## Conectarse al dashboard

Por defecto el ESP32 levanta su propio Access Point:

- **Red WiFi:** `PulsarScanner`
- **Contraseña:** `pulsar160`  *(cámbiala en `config.h`)*
- **Dashboard:** abre `http://192.168.4.1` o `http://pulsar.local`

Si prefieres que se conecte a tu red (banco de pruebas), pon `WIFI_AP_MODE` en
`false` y llena las credenciales STA en `config.h`.

Una vez dentro: **Conectar** → **Datos en vivo**. Para fallas, **Leer fallas**;
para borrarlas, **Borrar fallas** (pide confirmación).

---

## Calibrar el mapa de PIDs (importante)

Bajaj no publica el mapa de memoria de su ECU, así que el bloque de datos en
vivo de `PidCatalog.cpp` es una **plantilla** basada en el ordenamiento
típico de esa familia de ECUs. Para fijarlo contra **tu** moto:

1. Conecta y pulsa **"Barrido de IDs"** en el dashboard.
2. Observa el hex de cada Local Identifier (normalmente el `0x01` trae los datos).
3. Mueve acelerador / deja calentar el motor y mira qué bytes cambian.
4. Ajusta `offset`/`len`/`scale`/`bias` en `REC1_FIELDS` y recompila.

El procedimiento detallado está en `PROTOCOL.md` (sección 6). El resto del
firmware ya está completo; solo se calibra ese mapa.

---

## Probar sin la moto (emulador)

```bash
pip install pyserial
python ecu_emulator.py --port /dev/ttyUSB0   # o COM5 en Windows
```

Conecta un USB-TTL de 3.3 V directo a GPIO16/17 del ESP32 (sin el L9637D, es
banco). El emulador responde con datos que se mueven solos y dos DTCs de prueba,
para validar todo el flujo (estados, dashboard, lectura/borrado). Mira la
cabecera de `ecu_emulator.py` para el cableado.

---

## Seguridad y descargo

- **Riesgo eléctrico**: te conectas al bus de diagnóstico de la moto. Un error
  de cableado puede dañar la ECU. Verifica todo con multímetro y comparte GND.
  Revisa `HARDWARE.md`.
- **Borrar DTCs no repara nada**: si la causa sigue, el código volverá. Diagnostica
  primero.
- Úsalo bajo tu propio riesgo. Este proyecto no está afiliado a Bajaj.

---

## Adaptarlo a otra moto

Casi todo el firmware es genérico de KWP2000. Para otra moto suele bastar con
editar **solo `PidCatalog.cpp`**: método de arranque, direcciones, bloques de
datos en vivo y tabla de DTCs. El stack, el FSM, el dashboard y el emulador no
cambian.
