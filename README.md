# thinkled

Control the ThinkPad lid LED (the red dot on the "i") with smooth breathing, heartbeat, candle flicker, and more — all from the command line.

Since the LED only supports on/off, thinkled uses software PWM at 200 Hz to simulate brightness levels and smooth transitions.

Based on [alex01t/thinkpad-red-dot-led](https://github.com/alex01t/thinkpad-red-dot-led).

## Requirements

- Linux with `ec_sys` kernel module
- Root access
- Secure Boot **disabled** (required for EC register writes)

## Build & Install

```bash
make
sudo make install    # → /usr/local/bin/thinkled
```

No dependencies beyond libc and libm.

## Usage

```bash
sudo thinkled <pattern> [options]
```

### Patterns

| Pattern     | Effect                                    |
|-------------|-------------------------------------------|
| `on`        | Turn LED on                               |
| `off`       | Turn LED off                              |
| `blink`     | Classic on/off blink                      |
| `breathe`   | Smooth sine wave fade in/out              |
| `heartbeat` | Realistic double-pulse (ba-bump...pause)  |
| `pulse`     | Sharp flash, slow exponential fade out    |
| `sos`       | Morse code `...---...`                    |
| `candle`    | Random flickering flame                   |
| `custom`    | User-defined sequence via `--spec`        |

### Options

| Flag              | Description                          | Default |
|-------------------|--------------------------------------|---------|
| `-s, --speed <ms>`| Cycle duration in milliseconds       | 3000    |
| `-n, --count <n>` | Run N cycles then stop               | forever |
| `-d, --daemon`    | Run in background                    |         |
| `-S, --spec <str>`| Custom pattern spec (see below)      |         |

### Examples

```bash
sudo thinkled breathe                # smooth breathing
sudo thinkled heartbeat -s 1000      # fast heartbeat
sudo thinkled blink -n 5             # blink 5 times, then stop
sudo thinkled sos -d                 # SOS in background
sudo thinkled candle                 # flickering candle flame

# custom: double flash
sudo thinkled custom -S "on:100,off:50,on:100,off:750"

# custom: flash then fade out
sudo thinkled custom -S "on:50,fade:500,off:1000"
```

### Custom Pattern Format

Comma-separated steps of `<duty>:<duration_ms>`:

- `on:200` — full brightness for 200ms
- `off:500` — off for 500ms
- `fade:300` — smooth transition between surrounding steps
- `0.5:200` — 50% brightness (PWM) for 200ms

### Daemon Control

```bash
sudo thinkled sos -d         # start in background
sudo thinkled status         # check if running
sudo thinkled stop           # stop and turn LED off
kill -USR1 $(cat /tmp/thinkled.pid)   # cycle to next pattern
```

## How It Works

The ThinkPad lid LED is controlled by writing to Embedded Controller register offset `0x0C` via `/sys/kernel/debug/ec/ec0/io`:

| Value  | Effect         |
|--------|----------------|
| `0x8a` | LED on         |
| `0x0a` | LED off        |
| `0xca` | Hardware blink |

Since there's no hardware brightness control, thinkled toggles on/off at 200 Hz with varying duty cycles to simulate brightness levels — the same technique used in LED dimmers.

## License

MIT
