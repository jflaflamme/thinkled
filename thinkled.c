/*
 * thinkled - ThinkPad red dot LED controller
 * Software PWM patterns via EC register writes
 * Based on: https://github.com/alex01t/thinkpad-red-dot-led
 *
 * Build: gcc -O2 -o thinkled thinkled.c -lm
 * Usage: sudo ./thinkled <pattern> [options]
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define EC_IO_PATH   "/sys/kernel/debug/ec/ec0/io"
#define EC_OFFSET    12
#define LED_ON_VAL   0x8a
#define LED_OFF_VAL  0x0a
#define LED_BLINK_VAL 0xca
#define PID_FILE     "/tmp/thinkled.pid"

#define PWM_STEPS    50
#define PWM_FREQ     200

static int ec_fd = -1;
static volatile sig_atomic_t running = 1;
static volatile sig_atomic_t next_pattern = 0;

/* --- Patterns --- */
enum pattern {
    PAT_ON,
    PAT_OFF,
    PAT_BLINK,
    PAT_BREATHE,
    PAT_HEARTBEAT,
    PAT_PULSE,
    PAT_SOS,
    PAT_CANDLE,
    PAT_CUSTOM,
    PAT_COUNT
};

static const char *pattern_names[] = {
    "on", "off", "blink", "breathe", "heartbeat",
    "pulse", "sos", "candle", "custom"
};

/* --- Low-level --- */

static void led_write(unsigned char val)
{
    if (pwrite(ec_fd, &val, 1, EC_OFFSET) != 1)
        perror("pwrite");
}

static inline void led_on(void)  { led_write(LED_ON_VAL); }
static inline void led_off(void) { led_write(LED_OFF_VAL); }

static void sleep_us(long us)
{
    if (us <= 0) return;
    struct timespec ts = { .tv_sec = us / 1000000, .tv_nsec = (us % 1000000) * 1000 };
    nanosleep(&ts, NULL);
}

static void sleep_ms(long ms)
{
    sleep_us(ms * 1000);
}

/* Software PWM: hold a duty cycle for duration_ms */
static void pwm_hold(double duty, long duration_ms)
{
    long pwm_period_us = 1000000 / PWM_FREQ;
    long on_us = (long)(duty * pwm_period_us);
    long off_us = pwm_period_us - on_us;
    long total_us = duration_ms * 1000L;
    long elapsed = 0;

    while (elapsed < total_us && running) {
        if (on_us > 50) { led_on(); sleep_us(on_us); }
        if (off_us > 50) { led_off(); sleep_us(off_us); }
        elapsed += pwm_period_us;
    }
}

/* Software PWM fade from duty_start to duty_end over duration_ms */
static void pwm_fade(double from, double to, long duration_ms)
{
    long step_ms = duration_ms / PWM_STEPS;
    if (step_ms < 1) step_ms = 1;

    for (int i = 0; i < PWM_STEPS && running; i++) {
        double t = (double)i / (PWM_STEPS - 1);
        double duty = from + (to - from) * t;
        pwm_hold(duty, step_ms);
    }
}

/* --- Signal handlers --- */

static void handle_stop(int sig)
{
    (void)sig;
    running = 0;
}

static void handle_next(int sig)
{
    (void)sig;
    next_pattern = 1;
}

/* --- PID file for daemon / stop --- */

static void write_pidfile(void)
{
    FILE *f = fopen(PID_FILE, "w");
    if (f) {
        fprintf(f, "%d\n", getpid());
        fclose(f);
    }
}

static void remove_pidfile(void)
{
    unlink(PID_FILE);
}

static pid_t read_pidfile(void)
{
    FILE *f = fopen(PID_FILE, "r");
    if (!f) return 0;
    pid_t pid = 0;
    if (fscanf(f, "%d", &pid) != 1) pid = 0;
    fclose(f);
    return pid;
}

/* --- EC init --- */

static int ec_open(void)
{
    ec_fd = open(EC_IO_PATH, O_WRONLY);
    if (ec_fd < 0) {
        if (errno == ENOENT) {
            fprintf(stderr, "EC interface not found. Loading module...\n");
            if (system("modprobe -r ec_sys 2>/dev/null; modprobe ec_sys write_support=1") != 0) {
                fprintf(stderr, "Failed to load ec_sys module.\n");
                return -1;
            }
            ec_fd = open(EC_IO_PATH, O_WRONLY);
        }
        if (ec_fd < 0) {
            perror("open " EC_IO_PATH);
            fprintf(stderr,
                "Make sure:\n"
                "  1. Run as root\n"
                "  2. Secure Boot is disabled\n");
            return -1;
        }
    }
    return 0;
}

/* --- Pattern implementations --- */

static void pat_on(long cycle_ms, int count)
{
    (void)cycle_ms; (void)count;
    led_on();
    printf("LED on.\n");
}

static void pat_off(long cycle_ms, int count)
{
    (void)cycle_ms; (void)count;
    led_off();
    printf("LED off.\n");
}

static void pat_blink(long cycle_ms, int count)
{
    long half = cycle_ms / 2;
    int n = 0;
    while (running && (count == 0 || n < count)) {
        led_on();
        sleep_ms(half);
        if (!running) break;
        led_off();
        sleep_ms(half);
        n++;
    }
}

static void pat_breathe(long cycle_ms, int count)
{
    double duty[PWM_STEPS];
    for (int i = 0; i < PWM_STEPS; i++)
        duty[i] = sin((double)i / (PWM_STEPS - 1) * M_PI);

    long step_ms = cycle_ms / PWM_STEPS;
    int n = 0;
    while (running && (count == 0 || n < count)) {
        for (int i = 0; i < PWM_STEPS && running; i++)
            pwm_hold(duty[i], step_ms);
        n++;
    }
}

static void pat_heartbeat(long cycle_ms, int count)
{
    /* ba-bump ... pause  (like a real heartbeat) */
    int n = 0;
    while (running && (count == 0 || n < count)) {
        /* first beat */
        pwm_fade(0.0, 1.0, cycle_ms * 8 / 100);
        pwm_fade(1.0, 0.0, cycle_ms * 7 / 100);
        sleep_ms(cycle_ms * 5 / 100);
        /* second beat (stronger) */
        pwm_fade(0.0, 1.0, cycle_ms * 6 / 100);
        pwm_fade(1.0, 0.0, cycle_ms * 14 / 100);
        /* pause */
        led_off();
        sleep_ms(cycle_ms * 60 / 100);
        n++;
    }
}

static void pat_pulse(long cycle_ms, int count)
{
    /* sharp on, slow exponential fade out */
    int n = 0;
    while (running && (count == 0 || n < count)) {
        led_on();
        sleep_ms(cycle_ms * 5 / 100);
        /* slow fade */
        long fade_ms = cycle_ms * 70 / 100;
        long step_ms = fade_ms / PWM_STEPS;
        for (int i = 0; i < PWM_STEPS && running; i++) {
            double t = (double)i / (PWM_STEPS - 1);
            double duty = exp(-3.0 * t); /* exponential decay */
            pwm_hold(duty, step_ms);
        }
        led_off();
        sleep_ms(cycle_ms * 25 / 100);
        n++;
    }
}

/* Morse timing helper */
static void morse_unit(long unit_ms)
{
    sleep_ms(unit_ms); /* inter-element gap */
}

static void morse_dot(long unit_ms)
{
    led_on();
    sleep_ms(unit_ms);
    led_off();
    morse_unit(unit_ms);
}

static void morse_dash(long unit_ms)
{
    led_on();
    sleep_ms(unit_ms * 3);
    led_off();
    morse_unit(unit_ms);
}

static void pat_sos(long cycle_ms, int count)
{
    /* S = ...  O = ---  S = ... */
    long unit_ms = cycle_ms / 26; /* SOS = 26 units total */
    int n = 0;
    while (running && (count == 0 || n < count)) {
        /* S */
        for (int i = 0; i < 3 && running; i++) morse_dot(unit_ms);
        sleep_ms(unit_ms * 2); /* letter gap (3 total, 1 already from last dot) */
        /* O */
        for (int i = 0; i < 3 && running; i++) morse_dash(unit_ms);
        sleep_ms(unit_ms * 2);
        /* S */
        for (int i = 0; i < 3 && running; i++) morse_dot(unit_ms);
        /* word gap */
        sleep_ms(unit_ms * 7);
        n++;
    }
}

static void pat_candle(long cycle_ms, int count)
{
    /* Random flickering like a candle flame */
    unsigned int seed = (unsigned int)time(NULL);
    int n = 0;
    long total = 0;
    while (running && (count == 0 || total < (long)count * cycle_ms)) {
        double brightness = 0.4 + 0.6 * ((double)(rand_r(&seed) % 1000) / 1000.0);
        long hold = 30 + (rand_r(&seed) % 120); /* 30-150ms flicker */
        pwm_hold(brightness, hold);
        total += hold;
        n++;
    }
    (void)n;
}

/* --- Custom pattern parser --- */
/* Format: "on:200,off:100,on:50,off:800" or "1:200,0:100,0.5:50,0:800" */

struct custom_step {
    double duty;
    long ms;
};

static int parse_custom(const char *spec, struct custom_step *steps, int max_steps)
{
    int n = 0;
    const char *p = spec;

    while (*p && n < max_steps) {
        double duty;
        long ms;

        if (strncmp(p, "on:", 3) == 0) {
            duty = 1.0; p += 3;
        } else if (strncmp(p, "off:", 4) == 0) {
            duty = 0.0; p += 4;
        } else if (strncmp(p, "fade:", 5) == 0) {
            duty = -1.0; p += 5; /* special: fade marker */
        } else {
            char *end;
            duty = strtod(p, &end);
            if (end == p || *end != ':') {
                fprintf(stderr, "Parse error at: %s\n", p);
                return -1;
            }
            p = end + 1;
        }

        char *end;
        ms = strtol(p, &end, 10);
        if (end == p || ms <= 0) {
            fprintf(stderr, "Invalid duration at: %s\n", p);
            return -1;
        }
        p = end;

        steps[n].duty = duty;
        steps[n].ms = ms;
        n++;

        if (*p == ',') p++;
    }
    return n;
}

static void pat_custom_run(struct custom_step *steps, int nsteps, int count)
{
    int n = 0;
    while (running && (count == 0 || n < count)) {
        for (int i = 0; i < nsteps && running; i++) {
            if (steps[i].duty < -0.5) {
                /* fade: interpolate from previous to next */
                double from = (i > 0) ? steps[i - 1].duty : 0.0;
                double to = (i < nsteps - 1) ? steps[i + 1].duty : 0.0;
                if (from < 0) from = 0.0;
                if (to < 0) to = 0.0;
                pwm_fade(from, to, steps[i].ms);
            } else if (steps[i].duty < 0.01) {
                led_off();
                sleep_ms(steps[i].ms);
            } else if (steps[i].duty > 0.99) {
                led_on();
                sleep_ms(steps[i].ms);
            } else {
                pwm_hold(steps[i].duty, steps[i].ms);
            }
        }
        n++;
    }
}

/* --- Main --- */

static void usage(const char *prog)
{
    printf(
        "thinkled - ThinkPad red dot LED controller\n\n"
        "Usage: %s <pattern> [options]\n\n"
        "Patterns:\n"
        "  on          Turn LED on (stays on)\n"
        "  off         Turn LED off\n"
        "  blink       Classic blink\n"
        "  breathe     Smooth sine wave breathing\n"
        "  heartbeat   Realistic double-pulse heartbeat\n"
        "  pulse       Sharp on, slow fade out\n"
        "  sos         Morse code SOS (...---...)\n"
        "  candle      Random flickering candle flame\n"
        "  custom      User-defined pattern (requires --spec)\n"
        "  stop        Stop a running daemon\n"
        "  status      Show current LED/daemon state\n\n"
        "Options:\n"
        "  -s, --speed <ms>    Cycle duration in ms (default: 3000)\n"
        "  -n, --count <n>     Run N cycles then stop (0 = forever)\n"
        "  -d, --daemon        Run in background\n"
        "  -S, --spec <spec>   Custom pattern specification\n\n"
        "Custom pattern format:\n"
        "  Comma-separated steps: <duty>:<duration_ms>\n"
        "  duty: 'on', 'off', 'fade', or 0.0-1.0\n"
        "  Examples:\n"
        "    \"on:200,off:800\"              Simple blink\n"
        "    \"on:100,off:50,on:100,off:750\" Double flash\n"
        "    \"on:50,fade:500,off:1000\"     Flash then fade out\n"
        "    \"0.3:200,0.8:200,0.3:200\"    Dim-bright-dim\n\n"
        "Signals:\n"
        "  SIGUSR1     Cycle to next pattern\n"
        "  Ctrl+C      Stop and turn LED off\n\n"
        "Examples:\n"
        "  sudo %s breathe                 Default breathing\n"
        "  sudo %s heartbeat -s 1000       Fast heartbeat\n"
        "  sudo %s blink -n 5              Blink 5 times\n"
        "  sudo %s sos -d                  SOS in background\n"
        "  sudo %s custom -S \"on:100,off:50,on:100,off:750\"\n"
        "  sudo %s stop                    Stop daemon\n",
        prog, prog, prog, prog, prog, prog, prog);
}

int main(int argc, char *argv[])
{
    long speed_ms = 3000;
    int count = 0;
    int daemon_mode = 0;
    const char *spec = NULL;
    enum pattern pat = PAT_BREATHE;

    static struct option long_opts[] = {
        { "speed",  required_argument, NULL, 's' },
        { "count",  required_argument, NULL, 'n' },
        { "daemon", no_argument,       NULL, 'd' },
        { "spec",   required_argument, NULL, 'S' },
        { "help",   no_argument,       NULL, 'h' },
        { NULL, 0, NULL, 0 }
    };

    /* First non-option arg is the pattern name */
    if (argc < 2) {
        usage(argv[0]);
        return 1;
    }

    /* Check for pattern name as first arg */
    const char *pat_arg = argv[1];
    int pat_found = 0;

    if (strcmp(pat_arg, "stop") == 0) {
        pid_t pid = read_pidfile();
        if (pid > 0 && kill(pid, 0) == 0) {
            kill(pid, SIGTERM);
            printf("Stopped thinkled (pid %d)\n", pid);
        } else {
            printf("No running thinkled found.\n");
        }
        return 0;
    }

    if (strcmp(pat_arg, "status") == 0) {
        pid_t pid = read_pidfile();
        if (pid > 0 && kill(pid, 0) == 0)
            printf("thinkled running (pid %d)\n", pid);
        else
            printf("thinkled not running\n");
        return 0;
    }

    for (int i = 0; i < PAT_COUNT; i++) {
        if (strcmp(pat_arg, pattern_names[i]) == 0) {
            pat = (enum pattern)i;
            pat_found = 1;
            break;
        }
    }

    if (!pat_found) {
        fprintf(stderr, "Unknown pattern: %s\n", pat_arg);
        usage(argv[0]);
        return 1;
    }

    /* Parse remaining options (skip argv[1] which is pattern) */
    optind = 2;
    int opt;
    while ((opt = getopt_long(argc, argv, "s:n:dS:h", long_opts, NULL)) != -1) {
        switch (opt) {
        case 's': speed_ms = atol(optarg); break;
        case 'n': count = atoi(optarg); break;
        case 'd': daemon_mode = 1; break;
        case 'S': spec = optarg; break;
        case 'h': usage(argv[0]); return 0;
        default:  usage(argv[0]); return 1;
        }
    }

    if (speed_ms < 100 || speed_ms > 30000) {
        fprintf(stderr, "Speed must be 100-30000ms\n");
        return 1;
    }

    if (pat == PAT_CUSTOM && !spec) {
        fprintf(stderr, "Custom pattern requires --spec\n");
        return 1;
    }

    /* Parse custom pattern early to catch errors before daemonizing */
    struct custom_step csteps[64];
    int ncsteps = 0;
    if (spec) {
        ncsteps = parse_custom(spec, csteps, 64);
        if (ncsteps <= 0) return 1;
    }

    /* Stop any existing daemon */
    pid_t existing = read_pidfile();
    if (existing > 0 && kill(existing, 0) == 0) {
        kill(existing, SIGTERM);
        usleep(200000); /* let it clean up */
    }

    /* For on/off, just do it and exit (no need for EC loop) */
    if (pat == PAT_ON || pat == PAT_OFF) {
        if (ec_open() < 0) return 1;
        if (pat == PAT_ON) pat_on(speed_ms, count);
        else pat_off(speed_ms, count);
        close(ec_fd);
        remove_pidfile();
        return 0;
    }

    /* Daemon mode */
    if (daemon_mode) {
        pid_t pid = fork();
        if (pid < 0) { perror("fork"); return 1; }
        if (pid > 0) {
            printf("thinkled: %s in background (pid %d)\n", pattern_names[pat], pid);
            return 0;
        }
        setsid();
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) close(devnull);
        }
    }

    if (ec_open() < 0) return 1;

    signal(SIGINT, handle_stop);
    signal(SIGTERM, handle_stop);
    signal(SIGUSR1, handle_next);

    write_pidfile();

    if (!daemon_mode)
        printf("thinkled: %s (speed=%ldms, count=%d, Ctrl+C to stop)\n",
               pattern_names[pat], speed_ms, count);

    /* Main pattern loop - supports SIGUSR1 cycling */
    while (running) {
        if (next_pattern) {
            next_pattern = 0;
            pat = (enum pattern)((pat + 1) % PAT_COUNT);
            if (pat == PAT_ON || pat == PAT_OFF || pat == PAT_CUSTOM)
                pat = PAT_BLINK; /* skip non-looping patterns */
            if (!daemon_mode)
                printf("\nSwitched to: %s\n", pattern_names[pat]);
        }

        switch (pat) {
        case PAT_BLINK:     pat_blink(speed_ms, count); break;
        case PAT_BREATHE:   pat_breathe(speed_ms, count); break;
        case PAT_HEARTBEAT: pat_heartbeat(speed_ms, count); break;
        case PAT_PULSE:     pat_pulse(speed_ms, count); break;
        case PAT_SOS:       pat_sos(speed_ms, count); break;
        case PAT_CANDLE:    pat_candle(speed_ms, count); break;
        case PAT_CUSTOM:    pat_custom_run(csteps, ncsteps, count); break;
        default: break;
        }

        /* If count was specified and we're done, exit */
        if (count > 0) break;
    }

    led_off();
    close(ec_fd);
    remove_pidfile();
    if (!daemon_mode)
        printf("\nLED off, done.\n");
    return 0;
}
