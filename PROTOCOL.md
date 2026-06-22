# Protocolo — KWP2000 / ISO 14230 sobre K-Line

Cómo habla el scanner con la ECU de la Pulsar. Es una implementación propia de
**KWP2000 (ISO 14230)** sobre la capa física **K-Line (ISO 9141)**: un solo
cable, half-duplex, **10400 baudios, 8N1**.

---

## 1. Capa física

- **Un cable (K-Line)**, bidireccional, en reposo a nivel alto (~12 V).
- **10400 baud, 8 bits, sin paridad, 1 stop (8N1).**
- **Half-duplex con eco**: por el transceiver, todo lo que transmitimos vuelve a
  nuestro propio RX. El firmware lo consume byte a byte (`KLineTransport::write`)
  y el emulador de banco lo reproduce para que el comportamiento sea idéntico.

---

## 2. Arranque del enlace (init)

Hay dos métodos. El perfil de la moto (`src/PidCatalog.cpp`) elige cuál usar.

### Fast init (por defecto)

1. Bus en alto al menos `Tidle` (≈300 ms).
2. K-Line a **bajo 25 ms** (`TiniL`).
3. K-Line a **alto 25 ms** (`TiniH`).
4. Inmediatamente, el tester envía **StartCommunication (SID 0x81)**.
5. La ECU responde **0xC1 + KB1 + KB2** (key bytes).

Implementado en `KLineTransport::fastInitPulse()` + `Kwp2000::startCommunication()`.

### 5 baudios (alternativo)

1. Se envía la **dirección 0x33 a 5 baudios** (200 ms por bit, LSB primero):
   start (bajo) + 8 bits + stop (alto).
2. La ECU responde **0x55** (sincronía) + **KB1** + **KB2**.
3. El tester espera y devuelve la **inversión de KB2**.
4. Enlace establecido.

Implementado en `KLineTransport::fiveBaudInit()`. Si tu N160 no engancha con
fast init, cambia `init` a `InitMethod::FIVE_BAUD` en el perfil.

---

## 3. Formato de trama (ISO 14230)

```
   ┌──────┬──────┬──────┬───────┬───────────────────┬──────────┐
   │ Fmt  │ Tgt  │ Src  │ Len?  │  SID + datos ...   │ Checksum │
   └──────┴──────┴──────┴───────┴───────────────────┴──────────┘
```

- **Fmt**: bits 7-6 = modo de direccionamiento
  (`00` sin dirección, `10` físico, `11` funcional); bits 5-0 = **longitud de
  datos**. Si la longitud es 0, va un **byte de longitud aparte** (`Len`).
- **Tgt / Src**: dirección destino (ECU) y origen (tester). Solo presentes si el
  modo es físico/funcional. El perfil usa **Tgt = 0x11**, **Src = 0xF1**.
- **Checksum**: suma de 8 bits de todos los bytes anteriores.

El scanner usa direccionamiento **físico con cabecera de direcciones**. El
parser (`Kwp2000::recvFrame`) interpreta el `Fmt` que devuelve la ECU, así que
tolera respuestas con o sin direcciones / con o sin byte de longitud.

---

## 4. Servicios implementados

| SID  | Servicio                         | Respuesta + | Uso en el scanner                  |
|------|----------------------------------|-------------|------------------------------------|
| 0x81 | StartCommunication               | 0xC1        | Arranque (fast init)               |
| 0x82 | StopCommunication                | 0xC2        | Cierre limpio de sesión            |
| 0x10 | StartDiagnosticSession           | 0x50        | Abrir sesión de diagnóstico        |
| 0x3E | TesterPresent                    | 0x7E        | Keep-alive (cada 2 s)              |
| 0x1A | ReadEcuIdentification            | 0x5A        | Identificación de la ECU           |
| 0x21 | ReadDataByLocalIdentifier        | 0x61        | **Datos en vivo** (por bloques)    |
| 0x18 | ReadDTCByStatus                  | 0x58        | Leer códigos de falla              |
| 0x14 | ClearDiagnosticInformation       | 0x54        | Borrar códigos de falla            |

**Respuesta negativa:** `0x7F <SID_rechazado> <NRC>`. El campo `nrc` indica el
motivo (p. ej. `0x11` servicio no soportado, `0x31` fuera de rango).

**Keep-alive:** la norma deja caer la sesión si pasan más de `P3max` (≈5 s) sin
tráfico. El FSM manda TesterPresent cada **2 s**, y además **cualquier request
exitoso reinicia ese temporizador** (un poll de datos ya cuenta como presencia).

---

## 5. Mapa de datos en vivo (PID map)

El servicio 0x21 pide un **Local Identifier** y la ECU devuelve un **bloque** con
varios sensores de golpe. El scanner recorre los bloques definidos en
`catalog::liveRecords()` en round-robin.

Bloque `0x01` (plantilla actual, *datos del motor*):

| Offset | Bytes | Señal       | Crudo → Ingeniería | Unidad |
|--------|-------|-------------|--------------------|--------|
| 0      | 2     | RPM         | `× 0.25`           | rpm    |
| 2      | 1     | Acelerador  | `× 0.4706`         | %      |
| 3      | 1     | Temp. motor | `− 40`             | °C     |
| 4      | 1     | Temp. aire  | `− 40`             | °C     |
| 5      | 1     | MAP         | `× 0.5`            | kPa    |
| 6      | 1     | Batería     | `× 0.0775`         | V      |
| 7      | 1     | Avance enc. | `− 64`             | °      |
| 8      | 2     | Pulso iny.  | `× 0.004`          | ms     |
| 10     | 1     | Sonda O2    | `× 4.9`            | mV     |
| 11     | 1     | Marcha      | directo (0 = N)    | —      |
| 12     | 1     | Velocidad   | directo            | km/h   |
| 13     | 1     | Inclinación | `− 90`             | °      |

> ⚠ **Esta tabla es una plantilla, no un mapa verificado.** Bajaj no publica el
> layout de su ECU (Delphi MT05). Las posiciones y factores de arriba siguen el
> ordenamiento típico de esa familia, pero hay que confirmarlos contra **tu**
> moto. Ver la sección de calibración.

---

## 6. Calibración con el barrido de IDs (RAW SWEEP)

El scanner incluye una herramienta de descubrimiento para fijar el mapa real sin
documentación oficial:

1. Conecta con la moto y entra al dashboard.
2. Pulsa **"Barrido de IDs"**. El FSM recorre los Local Identifier `0x00`–`0x20`
   con el servicio 0x21 y muestra el **hex crudo** de cada respuesta en una
   tabla.
3. Identifica qué bloque trae datos (normalmente `0x01`). Para mapear cada byte:
   - **Acelera suavemente** y observa qué byte sube monótonamente → ése es el
     TPS (y RPM, 2 bytes que crecen rápido).
   - **Deja calentar el motor** y observa qué byte sube despacio → temp. motor.
   - **Con el motor apagado y switch en ON**, el byte de batería ≈ `voltaje /
     0.0775`.
4. Ajusta `offset`, `len`, `scale` y `bias` en `REC1_FIELDS` de
   `src/PidCatalog.cpp`, recompila y verifica que el dashboard muestre valores
   correctos.

Con eso, el resto del firmware (decodificación, gráficas, DTCs, estados) ya está
completo y no necesita cambios.

---

## 7. Códigos de falla (DTC)

Los DTC se devuelven como **2 bytes + 1 byte de estado** y se formatean según
**ISO 15031-6**:

```
   byte0 bits 7-6 → letra:  00=P  01=C  10=B  11=U
   byte0 bits 5-4 → primer dígito (0-3)
   byte0 bits 3-0 → segundo dígito (hex)
   byte1          → tercer y cuarto dígito (hex)
```

Ejemplo: `0x01 0x23` → **P0123**. El catálogo trae descripciones en español de
los códigos FI más comunes (TPS, MAP, IAT, temp. motor, inyector, bobina, sonda
O2, bomba, sensor de caída, etc.). Los que no estén en la tabla se muestran con
su código formateado de todas formas.

**Borrado:** es una acción destructiva; el dashboard pide confirmación antes de
enviar 0x14. Tras borrar, el scanner relee para confirmar que quedaron limpios.
