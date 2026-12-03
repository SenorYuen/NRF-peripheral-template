# RTT Logging on the nRF54LM20 DK

The nRF54LM20 DK has a J-Link OB debugger built in. This means you get
**SEGGER RTT** (Real-Time Transfer) logging for free over the IMCU USB
port — no UART wires, no USB-serial adapter, no COM port hunting.

---

## Why RTT instead of UART?

| | UART | RTT |
|--|------|-----|
| Wires | TX/RX pins consumed | Zero — uses SWD (already connected) |
| Speed | Limited by baud rate | ~1 MB/s (limited by J-Link bandwidth) |
| Pin conflict | Yes — competes with GPIO | None |
| Latency | Low | Very low (ring buffer in RAM) |
| Loss under load | Possible if host is slow | Circular buffer — oldest data dropped |

For this project, all `printk()` and `LOG_INF()` output goes to RTT
because `prj.conf` sets:

```kconfig
CONFIG_RTT_CONSOLE=y
CONFIG_LOG_BACKEND_RTT=y
CONFIG_UART_CONSOLE=n
CONFIG_LOG_BACKEND_UART=n
```

---

## Viewing RTT output

### nRF Connect for VS Code (easiest)

1. Flash the firmware.
2. In the **nRF Connect** panel → **Connected Devices** → your DK →
   click **Open RTT Terminal** (or press the terminal icon).
3. Output appears immediately.

### SEGGER J-Link RTT Viewer (Windows / macOS / Linux)

1. Download **J-Link Software** from [segger.com/downloads/jlink](https://www.segger.com/downloads/jlink).
2. Open **J-Link RTT Viewer**.
3. Connection: USB, Device `NRF54LM20B_M33` (or `NRF54LM20A_M33`),
   Interface SWD, Speed 4000 kHz.
4. RTT Control Block: auto-detect.
5. Click **OK**. Output appears in Terminal 0.

### `west rtt` (command line)

From an NCS shell with `west` available:

```bash
west rtt
```

This connects to the first attached J-Link and streams RTT channel 0.

---

## Reading the log format

```
[00:00:00.123] <inf> app: Sensor device is ready: max3010x@57
│              │     │    └─ message
│              │     └─ module name (LOG_MODULE_REGISTER)
│              └─ level: dbg / inf / wrn / err
└─ timestamp (uptime, hh:mm:ss.ms)
```

Modules in this project:

| Module | File | What it logs |
|--------|------|-------------|
| `app` | `main.c` | Boot messages, RED/IR sample values |
| `i2c_tour` | `i2c_tour.c` | PART_ID / REV_ID reads |
| `spi_tour` | `spi_tour.c` | SPI transaction results, READY errors |

---

## Increasing log verbosity

To see SPI debug messages (e.g. individual buffer dumps), change in
`prj.conf`:

```kconfig
CONFIG_SPI_LOG_LEVEL_DBG=y
```

For even more detail on the SPIM driver internals:

```kconfig
CONFIG_LOG_DEFAULT_LEVEL=4   # 4 = DEBUG
```

---

## Common issues

| Symptom | Fix |
|---------|-----|
| RTT Viewer shows nothing | Flash first, then connect. Attach within ~1 s of reset. |
| `Device not found` | Use IMCU USB port (not the nRF USB port if present). |
| Output stops mid-stream | RTT buffer full — increase `CONFIG_SEGGER_RTT_BUFFER_SIZE_UP` |
| Garbled output | Two clients connected to the same J-Link simultaneously |
