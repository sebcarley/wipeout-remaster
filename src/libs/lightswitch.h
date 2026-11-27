/*
 * lightswitch.h — drive the desk lights from a game. Single header, no
 * dependencies, C99. Copy this one file into the game and #include it.
 *
 * Needs the LightSwitch menu bar app running with "Let games control the
 * lights" ticked. If it is not running, every call here does nothing and
 * returns at once: a game never has to check, and never blocks.
 *
 *     #include "lightswitch.h"
 *
 *     ls_hello("My Game");            // once, at start-up (optional)
 *     ls_all(255, 0, 0);              // everything red
 *     ls_flash(255, 255, 255, 120);   // white flash, then back to red
 *     ls_tick();                      // about once a second while playing
 *     ls_release();                   // on quit: hand the lights back
 *
 * The lights also go back by themselves 30 seconds after the last call,
 * so a crash cannot leave them stuck. Protocol: see GAMES.md.
 */
#ifndef LIGHTSWITCH_H
#define LIGHTSWITCH_H

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

#define LS_PORT 47600

static inline void ls__send(const char *line) {
    static int fd = -1;
    static struct sockaddr_in to;
    if (fd < 0) {
        fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) return;
        fcntl(fd, F_SETFL, O_NONBLOCK);
        memset(&to, 0, sizeof to);
        to.sin_family = AF_INET;
        to.sin_port = htons(LS_PORT);
        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }
    sendto(fd, line, strlen(line), 0, (const struct sockaddr *)&to, sizeof to);
}

/* Names the game in the LightSwitch menu. */
static inline void ls_hello(const char *name) {
    char line[64];
    snprintf(line, sizeof line, "hello %.40s", name);
    ls__send(line);
}

/* Every zone of every device. */
static inline void ls_all(uint8_t r, uint8_t g, uint8_t b) {
    char line[32];
    snprintf(line, sizeof line, "all %02x%02x%02x", r, g, b);
    ls__send(line);
}

/* One device, one colour. device is "g560", "g203" or "keychron". */
static inline void ls_device(const char *device, uint8_t r, uint8_t g, uint8_t b) {
    char line[48];
    snprintf(line, sizeof line, "%.12s %02x%02x%02x", device, r, g, b);
    ls__send(line);
}

static inline void ls_speakers(uint8_t r, uint8_t g, uint8_t b) { ls_device("g560", r, g, b); }
static inline void ls_mouse(uint8_t r, uint8_t g, uint8_t b)    { ls_device("g203", r, g, b); }
static inline void ls_keyboard(uint8_t r, uint8_t g, uint8_t b) { ls_device("keychron", r, g, b); }

/* The mouse's three LEDs separately, each 0xRRGGBB: left, middle, right
 * (LED 1, 2, 3). See GAMES.md, "The mouse's three LEDs". */
static inline void ls_mouse_leds(uint32_t led1, uint32_t led2, uint32_t led3) {
    char line[48];
    snprintf(line, sizeof line, "g203 %06x %06x %06x", led1 & 0xFFFFFF, led2 & 0xFFFFFF, led3 & 0xFFFFFF);
    ls__send(line);
}

/* A colour for every key: `spec` is the base colour and any number of
 * keys=colour words, e.g. "000040 wasd,arrows=ff0000 1-5=ff8800".
 * At most one layout a second is shown. See GAMES.md, "Key layouts". */
static inline void ls_keyboard_layout(const char *spec) {
    char line[480];
    snprintf(line, sizeof line, "keychron layout %s", spec);
    ls__send(line);
}

/* A few keys (at most six, named as for layouts, e.g. "w,a,s,d") blink a
 * colour and go back to what was there. ms 200-2000 (0 = 300), times
 * 1-5 (0 = once). See GAMES.md, "Blinking keys". */
static inline void ls_keyboard_blink(const char *keys, uint8_t r, uint8_t g, uint8_t b, int ms, int times) {
    char line[128];
    snprintf(line, sizeof line, "keychron blink %.60s %02x%02x%02x %d %d", keys, r, g, b,
             ms > 0 ? ms : 300, times > 0 ? times : 1);
    ls__send(line);
}

/* A sound mode: LightSwitch follows what the Mac is playing and drives the
 * lights itself. device is "all", "g560", "g203" or "keychron"; mode is
 * "spectrum", "split", "beats", "chase", "fire" or "rainbow".
 * See GAMES.md, "Sound modes". */
static inline void ls_sound(const char *device, const char *mode) {
    char line[64];
    snprintf(line, sizeof line, "%.12s sound %.12s", device, mode);
    ls__send(line);
}

/* The "pulse" sound mode: this colour, pulsing with the sound. */
static inline void ls_sound_pulse(const char *device, uint8_t r, uint8_t g, uint8_t b) {
    char line[64];
    snprintf(line, sizeof line, "%.12s sound pulse %02x%02x%02x", device, r, g, b);
    ls__send(line);
}

/* The keyboard's own effects: started once, they then run by themselves.
 * At most one change every 4 seconds is shown; never call these per
 * beat. ms is the period (0 = the default speed). See GAMES.md,
 * "Keyboard effects". */
static inline void ls_keyboard_breathe(uint8_t r, uint8_t g, uint8_t b, int ms) {
    char line[56];
    if (ms > 0) snprintf(line, sizeof line, "keychron breathe %02x%02x%02x %d", r, g, b, ms);
    else        snprintf(line, sizeof line, "keychron breathe %02x%02x%02x", r, g, b);
    ls__send(line);
}

static inline void ls_keyboard_cycle(int ms) {
    char line[40];
    if (ms > 0) snprintf(line, sizeof line, "keychron cycle %d", ms);
    else        snprintf(line, sizeof line, "keychron cycle");
    ls__send(line);
}

static inline void ls_keyboard_wave(int ms) {
    char line[40];
    if (ms > 0) snprintf(line, sizeof line, "keychron wave %d", ms);
    else        snprintf(line, sizeof line, "keychron wave");
    ls__send(line);
}

/* The four speaker zones separately, each 0xRRGGBB:
 * left front, right front, left rear, right rear. */
static inline void ls_speaker_zones(uint32_t left_front, uint32_t right_front,
                                    uint32_t left_rear, uint32_t right_rear) {
    char line[64];
    snprintf(line, sizeof line, "g560 %06x %06x %06x %06x",
             left_front & 0xFFFFFF, right_front & 0xFFFFFF, left_rear & 0xFFFFFF, right_rear & 0xFFFFFF);
    ls__send(line);
}

/* The speakers' own effects: started once, they then run by themselves
 * with nothing more sent, so they cost nothing while the game plays.
 * ms is the period (0 = the default speed). See GAMES.md. */
static inline void ls_speakers_breathe(uint8_t r, uint8_t g, uint8_t b, int ms) {
    char line[48];
    if (ms > 0) snprintf(line, sizeof line, "g560 breathe %02x%02x%02x %d", r, g, b, ms);
    else        snprintf(line, sizeof line, "g560 breathe %02x%02x%02x", r, g, b);
    ls__send(line);
}

static inline void ls_speakers_cycle(int ms) {
    char line[32];
    if (ms > 0) snprintf(line, sizeof line, "g560 cycle %d", ms);
    else        snprintf(line, sizeof line, "g560 cycle");
    ls__send(line);
}

/* The speakers pulse this colour with the sound they are playing. */
static inline void ls_speakers_pulse(uint8_t r, uint8_t g, uint8_t b) {
    char line[32];
    snprintf(line, sizeof line, "g560 pulse %02x%02x%02x", r, g, b);
    ls__send(line);
}

/* Everything flashes this colour for `ms` milliseconds (20–2000), then
 * returns to whatever the game last set. */
static inline void ls_flash(uint8_t r, uint8_t g, uint8_t b, int ms) {
    char line[48];
    snprintf(line, sizeof line, "flash %02x%02x%02x %d", r, g, b, ms);
    ls__send(line);
}

/* Keeps control without changing anything. Call about once a second. */
static inline void ls_tick(void) { ls__send("ping"); }

/* Hands the lights back to the user's own setting. */
static inline void ls_release(void) { ls__send("release"); }

#endif /* LIGHTSWITCH_H */
