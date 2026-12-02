/*
 *   Wii Remote Plus emulation for Bloopair
 *
 *   Makes a controller with a gyroscope (DualSense, DualShock 4, Switch Pro
 *   Controller) show up as a Wii Remote Plus with a Classic Controller Pro
 *   attached. The controller's gyro is reported through the emulated
 *   MotionPlus, its buttons and sticks through the emulated Classic Controller.
 *
 *   The MotionPlus emulation (registers, activation, passthrough frames,
 *   calibration and the "challenge") follows Dolphin's emulated MotionPlus:
 *   <https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/Core/HW/WiimoteEmu/MotionPlus.cpp>
 *   Protocol information: <https://wiibrew.org/wiki/Wiimote>
 *
 *   Toggle: hold Minus + Left stick click + Right stick click for one second.
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 2 of the License, or
 *   (at your option) any later version.
 */

#include "wiimote_plus.h"
#include "controllers.h"
#include "main.h"
#include "utils.h"
#include "wiimote_crypto.h"
#include "wiimote_plus_consts.h"
#include "fsa.h"
#include "wud.h"

// from controllers/switch_controller.c
void controllerSetLed_switch(Controller* controller, uint8_t led);

int vsnprintf(char* str, size_t size, const char* format, va_list ap);
int snprintf(char* str, size_t size, const char* format, ...);

#ifdef WMPLUS_LOG
/* ------------------------------------------------------------------------- */
/* Diagnostic log: sd:/wiiu/bloopair/wmplus.txt (WMPLUS_LOG)                  */
/* ------------------------------------------------------------------------- */

#define WMLOG_PATH       BLOOPAIR_MOUNT_PATH "/wiiu/bloopair/wmplus.txt"
#define WMLOG_BUF_SIZE   256
#define WMLOG_MAX_BYTES  (512 * 1024)

static int logSemaphore = -1;
static int logFile = -1;
static char* logBuf = NULL;
static uint32_t logBytes = 0;
static uint16_t logRetry = 0;

static void wmlog(const char* fmt, ...)
{
    if (gFsaHandle < 0 || logBytes > WMLOG_MAX_BYTES) {
        return;
    }
    // after a failure, only retry every 50 log calls
    if (logRetry) {
        logRetry--;
        return;
    }

    if (logSemaphore < 0) {
        logSemaphore = IOS_CreateSemaphore(1, 1);
        if (logSemaphore < 0) {
            logRetry = 50;
            return;
        }
    }

    IOS_WaitSemaphore(logSemaphore, 0);

    if (!logBuf) {
        logBuf = IOS_AllocAligned(CROSS_PROCESS_HEAP_ID, WMLOG_BUF_SIZE, 0x40);
        if (!logBuf) {
            logRetry = 50;
            IOS_SignalSemaphore(logSemaphore);
            return;
        }
    }

    if (logFile < 0) {
        // the bloopair folder always exists (paired devices are stored in it)
        if (FSA_OpenFile(gFsaHandle, WMLOG_PATH, "w", &logFile) < 0) {
            logFile = -1;
            logRetry = 50;
            IOS_SignalSemaphore(logSemaphore);
            return;
        }
    }

    uint64_t time;
    IOS_GetAbsTime64(&time);
    int n = snprintf(logBuf, WMLOG_BUF_SIZE, "%lu.%03lu ", (uint32_t) (time / 1000000), (uint32_t) ((time / 1000) % 1000));

    va_list args;
    va_start(args, fmt);
    n += vsnprintf(logBuf + n, WMLOG_BUF_SIZE - n - 1, fmt, args);
    va_end(args);
    if (n > WMLOG_BUF_SIZE - 2) {
        n = WMLOG_BUF_SIZE - 2;
    }
    logBuf[n++] = '\n';

    if (FSA_WriteFile(gFsaHandle, logBuf, 1, n, logFile, 0) < 0) {
        FSA_CloseFile(gFsaHandle, logFile);
        logFile = -1;
        logRetry = 50;
    } else {
        FSA_FlushFile(gFsaHandle, logFile);
        logBytes += n;
    }

    IOS_SignalSemaphore(logSemaphore);
}

static void wmlogHex(const char* prefix, const uint8_t* data, uint16_t len)
{
    char hex[3 * 24 + 1];
    uint16_t n = MIN(len, 24);
    for (uint16_t i = 0; i < n; i++) {
        snprintf(hex + i * 3, 4, "%02x ", data[i]);
    }
    hex[n * 3] = '\0';
    wmlog("%s (%u): %s", prefix, len, hex);
}
#else
#define wmlog(...)    do { } while (0)
#define wmlogHex(...) do { } while (0)
#endif

// ticks are 10ms (the report thread interval)
#define TICKS_MS(ms) ((ms) / 10)

#define COMBO_HOLD_TICKS     TICKS_MS(1000)
#define RUMBLE_TICKS         TICKS_MS(200)
// mode feedback: pro controller = one long buzz, wii remote plus = two short buzzes
#define FEEDBACK_LONG_TICKS   TICKS_MS(500)
#define FEEDBACK_DOUBLE_TICKS TICKS_MS(400)
#define EXT_REPLUG_TICKS     TICKS_MS(50)

// MotionPlus challenge states (register 0xF7)
#define CHALLENGE_ACTIVATING        0x00
#define CHALLENGE_PREPARING_X       0x02
#define CHALLENGE_PARAM_X_READY     0x0e
#define CHALLENGE_PREPARING_Y       0x14
#define CHALLENGE_PARAM_Y_READY     0x1a

#define MPLS_MODE_DISABLED  0x04
#define MPLS_MODE_NUNCHUK   0x05
#define MPLS_MODE_CLASSIC   0x07

// Wiimote core button bits (first byte in the high byte, second byte in the low byte)
#define CORE_LEFT   0x0100
#define CORE_RIGHT  0x0200
#define CORE_DOWN   0x0400
#define CORE_UP     0x0800
#define CORE_PLUS   0x1000
#define CORE_TWO    0x0001
#define CORE_ONE    0x0002
#define CORE_B      0x0004
#define CORE_A      0x0008
#define CORE_MINUS  0x0010
#define CORE_HOME   0x0080

// Classic controller ID (Classic Controller Pro)
static const uint8_t classic_id[6] = { 0x01, 0x00, 0xa4, 0x20, 0x01, 0x01 };

// Calibration of the emulated classic controller sticks (8 bit precision)
#define CC_CAL_CENTER  0x80
#define CC_CAL_RADIUS  0x60

// Pro controller axis range used by bloopair internally
#define PRO_AXIS_MAX   1140

// Emulated accelerometer (8 bit values like the eeprom calibration)
#define ACCEL_ZERO_G   0x80
#define ACCEL_ONE_G    0x9a

// Controllers which were switched to Wii Remote Plus mode, so they come back
// in that mode after reconnecting (kept until the console is rebooted)
static uint8_t knownWiimoteModeBdas[BTA_HH_MAX_KNOWN][6];
static uint8_t knownWiimoteModeCount = 0;

static int findKnownBda(const uint8_t* bda)
{
    for (int i = 0; i < knownWiimoteModeCount; i++) {
        if (memcmp(knownWiimoteModeBdas[i], bda, 6) == 0) {
            return i;
        }
    }
    return -1;
}

// The controllers in Wii Remote Plus mode are stored on the SD card, so the mode survives
// a console restart: sd:/wiiu/bloopair/wmplus_mode.bin = count (1 byte) + 6 bytes per controller.
#define MODE_FILE_PATH BLOOPAIR_MOUNT_PATH "/wiiu/bloopair/wmplus_mode.bin"
#define MODE_FILE_SIZE (1 + 6 * BTA_HH_MAX_KNOWN)

static int modesLoaded = 0;

static void loadModes(void)
{
    if (modesLoaded || gFsaHandle < 0) {
        return;
    }
    modesLoaded = 1;

    uint8_t* buf = IOS_AllocAligned(CROSS_PROCESS_HEAP_ID, 0x100, 0x40);
    if (!buf) {
        return;
    }

    int file = -1;
    if (FSA_OpenFile(gFsaHandle, MODE_FILE_PATH, "r", &file) >= 0) {
        memset(buf, 0, 0x100);
        int read = FSA_ReadFile(gFsaHandle, buf, 1, MODE_FILE_SIZE, file, 0);
        FSA_CloseFile(gFsaHandle, file);
        if (read >= 1 && buf[0] <= BTA_HH_MAX_KNOWN && read >= 1 + 6 * buf[0]) {
            knownWiimoteModeCount = buf[0];
            for (int i = 0; i < buf[0]; i++) {
                memcpy(knownWiimoteModeBdas[i], buf + 1 + 6 * i, 6);
            }
        }
    }

    IOS_Free(CROSS_PROCESS_HEAP_ID, buf);
}

static void saveModes(void)
{
    if (gFsaHandle < 0) {
        return;
    }

    uint8_t* buf = IOS_AllocAligned(CROSS_PROCESS_HEAP_ID, 0x100, 0x40);
    if (!buf) {
        return;
    }

    memset(buf, 0, 0x100);
    buf[0] = knownWiimoteModeCount;
    for (int i = 0; i < knownWiimoteModeCount; i++) {
        memcpy(buf + 1 + 6 * i, knownWiimoteModeBdas[i], 6);
    }

    int file = -1;
    if (FSA_OpenFile(gFsaHandle, MODE_FILE_PATH, "w", &file) >= 0) {
        FSA_WriteFile(gFsaHandle, buf, 1, 1 + 6 * knownWiimoteModeCount, file, 0);
        FSA_FlushFile(gFsaHandle, file);
        FSA_CloseFile(gFsaHandle, file);
    }

    IOS_Free(CROSS_PROCESS_HEAP_ID, buf);
}

static void rememberBda(const uint8_t* bda, int enabled)
{
    int idx = findKnownBda(bda);
    if (enabled && idx < 0) {
        if (knownWiimoteModeCount < BTA_HH_MAX_KNOWN) {
            memcpy(knownWiimoteModeBdas[knownWiimoteModeCount++], bda, 6);
        }
    } else if (!enabled && idx >= 0) {
        knownWiimoteModeCount--;
        if (idx != knownWiimoteModeCount) {
            memcpy(knownWiimoteModeBdas[idx], knownWiimoteModeBdas[knownWiimoteModeCount], 6);
        }
    }
}

int WiimotePlus_IsSupported(Controller* controller)
{
    return controller->hasMotion;
}

/* ------------------------------------------------------------------------- */
/* Reports to the console                                                    */
/* ------------------------------------------------------------------------- */

static uint16_t buildCoreButtons(const BloopairReportBuffer* mapped)
{
    uint16_t core = 0;
    // The Classic Controller has no stick buttons, so they're free to use for
    // the buttons of the Wii Remote itself. Splatoon asks you to press "2" on
    // the Wii Remote to activate the motion controls.
    if (mapped->buttons & BTN(BLOOPAIR_PRO_BUTTON_STICK_L))
        core |= CORE_ONE;
    if (mapped->buttons & (BTN(BLOOPAIR_PRO_BUTTON_STICK_R) | BTN(BLOOPAIR_PRO_RESERVED)))
        core |= CORE_TWO;
    return core;
}

static void sendStatusReport(Controller* controller, int extConnected)
{
    WiimotePlusState* wm = &controller->wm;

    BloopairReportBuffer mapped;
    mapControllerInput(controller, &controller->reportBuffer, &mapped);

    uint8_t rep[7];
    uint16_t core = buildCoreButtons(&mapped);
    rep[0] = WM_REPORT_ID_STATUS;
    rep[1] = core >> 8;
    rep[2] = core & 0xff;
    // flags: 0x01 battery low, 0x02 extension connected, 0x04 speaker, 0x08 ir
    uint8_t flags = extConnected ? 0x02 : 0x00;
    if (controller->irEnabled) {
        flags |= 0x08;
    }
    rep[3] = (flags & 0xf) | ((wm->ledMask & 0xf) << 4);
    rep[4] = 0;
    rep[5] = 0;
    rep[6] = 0x40 + MIN(controller->battery, 4) * 0x2c; // 0x40-0xf0, roughly a real wiimote's battery range
    wmlogHex("STATUS", rep, sizeof(rep));
    sendInputData(controller->handle, rep, sizeof(rep));
}

static void sendAck(Controller* controller, uint8_t report, uint8_t result)
{
    uint8_t rep[5] = { WM_REPORT_ID_ACKNOWLEDGE, 0, 0, report, result };
    if (result != 0) {
        wmlogHex("ACK-ERR", rep, sizeof(rep));
    }
    sendInputData(controller->handle, rep, sizeof(rep));
}

// Simulates unplugging and re-plugging the extension, which makes padscore re-detect it
static void signalExtensionChange(Controller* controller)
{
    // A real wiimote stops sending data reports after an extension change
    // until the host sets the reporting mode again
    controller->dataReportingMode = 0;
    sendStatusReport(controller, 0);
    controller->wm.pendingStatusTicks = EXT_REPLUG_TICKS;
}

/* ------------------------------------------------------------------------- */
/* Registers                                                                 */
/* ------------------------------------------------------------------------- */

static uint8_t classicCalibrationByte(uint8_t offset)
{
    // 0x00-0x0b: max/min/center for LX, LY, RX, RY; 0x0c-0x0d: trigger neutrals; 0x0e-0x0f: checksum
    static uint8_t cal[16];
    static uint8_t calInit = 0;
    if (!calInit) {
        for (int i = 0; i < 4; i++) {
            cal[i * 3 + 0] = CC_CAL_CENTER + CC_CAL_RADIUS;
            cal[i * 3 + 1] = CC_CAL_CENTER - CC_CAL_RADIUS;
            cal[i * 3 + 2] = CC_CAL_CENTER;
        }
        cal[12] = 0;
        cal[13] = 0;
        uint8_t sum = 0x55;
        for (int i = 0; i < 14; i++) {
            sum += cal[i];
        }
        cal[14] = sum;
        cal[15] = sum + 0x55;
        calInit = 1;
    }
    return cal[offset & 0xf];
}

// Register space of the classic controller (0xA4xxxx while the M+ is inactive)
static uint8_t readClassicRegister(Controller* controller, uint8_t addr)
{
    if (addr >= 0x20 && addr < 0x40) {
        // calibration, repeated twice
        return classicCalibrationByte(addr - 0x20);
    }
    if (addr == 0xfe) {
        return controller->wm.classicFormat;
    }
    if (addr >= 0xfa) {
        return classic_id[addr - 0xfa];
    }
    return 0;
}

// Register space of the MotionPlus (0xA6xxxx while inactive, 0xA4xxxx while active)
static uint8_t readMplsRegister(Controller* controller, uint8_t addr)
{
    WiimotePlusState* wm = &controller->wm;

    if (addr >= 0x20 && addr < 0x40) {
        return mpls_calibration[addr - 0x20];
    }
    if (addr >= 0x40 && addr < 0x50) {
        // calibration of the extension on the passthrough port
        return classicCalibrationByte(addr - 0x40);
    }
    if (addr >= 0x50 && addr < 0x90) {
        const uint8_t* data = NULL;
        if (wm->challengeState == CHALLENGE_PARAM_X_READY) {
            data = mpls_challenge_x;
        } else if (wm->challengeState == CHALLENGE_PARAM_Y_READY) {
            data = wm->challengeType ? mpls_challenge_y1 : mpls_challenge_y0;
            if (!wm->challengeReadPulsed) {
                wm->challengeReadPulsed = 1;
                wmlog("console is reading the challenge answer");
            }
        }
        return data ? data[addr - 0x50] : 0;
    }

    // 0xF0-0xF5 and 0xF7 of an inactive M+, values from a real MotionPlus dump (wiibrew)
    if (!wm->mplsActive) {
        if (addr >= 0xf0 && addr <= 0xf5) {
            return 0xff;
        }
        if (addr == 0xf7) {
            return 0x10;
        }
    }

    switch (addr) {
    case 0xf1: return wm->challengeType;
    case 0xf6: return classic_id[4];
    case 0xf7: return wm->challengeState;
    case 0xf8: return classic_id[0];
    case 0xf9: return classic_id[5];
    // identifier
    case 0xfa: return 0x01; // integrated (Wii Remote Plus)
    case 0xfb: return 0x00;
    case 0xfc: return wm->mplsActive ? 0xa4 : 0xa6;
    case 0xfd: return 0x20;
    case 0xfe: return wm->mplsActive ? wm->mplsMode : 0x00;
    case 0xff: return 0x05;
    }

    return 0;
}

static uint8_t readEeprom(uint32_t addr)
{
    // 0x00-0x0a and 0x0b-0x15: IR calibration (2 copies)
    // 0x16-0x1f and 0x20-0x29: accelerometer calibration (2 copies)
    if (addr < 0x16) {
        uint8_t off = addr % 11;
        // all zeros + checksum
        return off == 10 ? 0x55 : 0;
    }
    if (addr < 0x2a) {
        static const uint8_t accel_cal[10] = {
            ACCEL_ZERO_G, ACCEL_ZERO_G, ACCEL_ZERO_G, 0,
            ACCEL_ONE_G, ACCEL_ONE_G, ACCEL_ONE_G, 0,
            0, (uint8_t) (0x55 + ACCEL_ZERO_G * 3 + ACCEL_ONE_G * 3),
        };
        return accel_cal[(addr - 0x16) % 10];
    }
    return 0;
}

static void sendReadData(Controller* controller, uint8_t result, uint16_t offset, const uint8_t* data, uint8_t size)
{
    uint8_t rep[22];
    memset(rep, 0, sizeof(rep));
    rep[0] = WM_REPORT_ID_MEMORY_DATA;
    // core buttons stay 0
    rep[3] = ((size ? size - 1 : 0) << 4) | (result & 0xf);
    rep[4] = offset >> 8;
    rep[5] = offset & 0xff;
    if (data && size) {
        memcpy(&rep[6], data, size);
    }
    wmlogHex("READ", rep, sizeof(rep));
    sendInputData(controller->handle, rep, sizeof(rep));
}

static void handleRead(Controller* controller, uint32_t address, uint16_t len)
{
    WiimotePlusState* wm = &controller->wm;
    uint8_t space = address >> 24;
    uint32_t offset = address & 0xffffff;

    DEBUG_PRINT("wm+: read 0x%08lx size %d\n", address, len);

    if (len == 0) {
        sendReadData(controller, 8, offset, NULL, 0);
        return;
    }

    enum { REGION_EEPROM, REGION_CLASSIC, REGION_MPLS, REGION_ZERO } region;
    if ((space & 0x04) == 0) {
        region = REGION_EEPROM;
        if (offset + len > 0x1700) {
            sendReadData(controller, 8, offset, NULL, 0);
            return;
        }
    } else {
        uint8_t dev = (offset >> 16) & 0xfe;
        if (dev == 0xa4) {
            region = wm->mplsActive ? REGION_MPLS : REGION_CLASSIC;
        } else if (dev == 0xa6) {
            if (wm->mplsActive) {
                // the M+ doesn't respond on 0xA6 while activated
                sendReadData(controller, 7, offset, NULL, 0);
                return;
            }
            region = REGION_MPLS;
        } else if (dev == 0xb0 || dev == 0xa2) {
            region = REGION_ZERO;
        } else {
            sendReadData(controller, 8, offset, NULL, 0);
            return;
        }
    }

    uint32_t pos = 0;
    while (pos < len) {
        uint8_t chunk[16];
        uint8_t size = MIN(16, len - pos);
        uint32_t cur = offset + pos;

        for (uint8_t i = 0; i < size; i++) {
            uint32_t a = cur + i;
            switch (region) {
            case REGION_EEPROM:  chunk[i] = readEeprom(a); break;
            case REGION_CLASSIC: chunk[i] = readClassicRegister(controller, a & 0xff); break;
            case REGION_MPLS:    chunk[i] = readMplsRegister(controller, a & 0xff); break;
            default:             chunk[i] = 0; break;
            }
        }

        // reads from an encrypted extension are encrypted
        if (region == REGION_CLASSIC && wm->extEncrypted) {
            wiimoteEncrypt(&controller->cryptoState, chunk, chunk, cur & 0xff, size);
        }

        sendReadData(controller, 0, cur, chunk, size);
        pos += size;
    }
}

static void activateMpls(Controller* controller, uint8_t mode)
{
    WiimotePlusState* wm = &controller->wm;

    DEBUG_PRINT("wm+: M+ activated, mode %x\n", mode);
    wmlog("M+ activated, mode %02x", mode);
    wm->mplsActive = 1;
    wm->mplsMode = mode;
    wm->mplsFrame = 0;
    wm->challengeState = CHALLENGE_ACTIVATING;
    wm->challengeType = 0;
    // the M+ is busy for ~20ms after activation, then starts preparing parameter x
    wm->challengeTimer = TICKS_MS(20);
    // M+ data is never encrypted
    wm->extEncrypted = 0;

    wm->f0Written = 0;

    signalExtensionChange(controller);
}

static void deactivateMpls(Controller* controller)
{
    WiimotePlusState* wm = &controller->wm;

    DEBUG_PRINT("wm+: M+ deactivated\n");
    wmlog("M+ deactivated");
    wm->mplsActive = 0;
    wm->mplsMode = 0;
    wm->challengeState = CHALLENGE_ACTIVATING;
    wm->challengeTimer = 0;
    wm->extEncrypted = 0;
    wm->f0Written = 0;
    wm->classicFormat = 1;

    signalExtensionChange(controller);
}

static void handleWrite(Controller* controller, uint32_t address, const uint8_t* data, uint8_t len)
{
    WiimotePlusState* wm = &controller->wm;
    uint8_t space = address >> 24;
    uint32_t offset = address & 0xffffff;
    uint8_t dev = (offset >> 16) & 0xfe;
    uint8_t reg = offset & 0xff;

    DEBUG_PRINT("wm+: write 0x%08lx size %d data %02x\n", address, len, len ? data[0] : 0);

    if (len == 0 || len > 16) {
        sendAck(controller, WM_REPORT_ID_MEMORY_WRITE, 8);
        return;
    }

    if ((space & 0x04) == 0) {
        // eeprom writes are just accepted
        sendAck(controller, WM_REPORT_ID_MEMORY_WRITE, 0);
        return;
    }

    if (dev == 0xa2) {
        // speaker; same responses bloopair uses for the pro controller (no speaker)
        if (reg == 0x08) {
            sendAck(controller, WM_REPORT_ID_MEMORY_WRITE, 7);
        } else {
            sendAck(controller, WM_REPORT_ID_MEMORY_WRITE, 0);
        }
        return;
    }

    if (dev == 0xa4 && !wm->mplsActive) {
        // classic controller
        switch (reg) {
        case 0x40:
            if (len == 6) {
                memcpy(controller->extensionKey, data, 6);
            }
            break;
        case 0x46:
            if (len == 6) {
                memcpy(controller->extensionKey + 6, data, 6);
            }
            break;
        case 0x4c:
            if (len == 4) {
                memcpy(controller->extensionKey + 12, data, 4);
                wiimoteCryptoInit(&controller->cryptoState, controller->extensionKey);
                // Like a real extension (see Dolphin's EncryptedExtension), the key alone
                // doesn't enable encryption, register 0xF0 decides. Only if 0xF0 was never
                // written fall back to encrypting once a key is set.
                if (!wm->f0Written) {
                    wm->extEncrypted = 1;
                }
            }
            break;
        case 0xf0:
            // 0xAA = encrypted, anything else (usually 0x55) = unencrypted
            wm->f0Written = 1;
            wm->extEncrypted = (data[0] == 0xaa);
            break;
        case 0xfe:
            // data format
            wm->classicFormat = (data[0] == 0x03) ? 3 : 1;
            break;
        }
        sendAck(controller, WM_REPORT_ID_MEMORY_WRITE, 0);
        return;
    }

    if (dev == 0xa4 && wm->mplsActive) {
        // activated motion plus
        sendAck(controller, WM_REPORT_ID_MEMORY_WRITE, 0);

        // a write can cover several registers, handle the interesting ones
        for (uint8_t i = 0; i < len; i++) {
            uint8_t r = reg + i;
            uint8_t v = data[i];
            if (r == 0xf0) {
                // any write here deactivates the M+ and activates the passthrough extension
                deactivateMpls(controller);
                return;
            } else if (r == 0xf1) {
                wm->challengeType = v;
                if (wm->challengeState == CHALLENGE_PARAM_X_READY) {
                    wm->challengeState = CHALLENGE_PREPARING_Y;
                    // y0 is prepared almost instantly on a real M+, y1 takes longer
                    wm->challengeTimer = v ? TICKS_MS(500) : TICKS_MS(30);
                }
            } else if (r == 0xfe) {
                if (v == MPLS_MODE_DISABLED || v == MPLS_MODE_NUNCHUK || v == MPLS_MODE_CLASSIC) {
                    wm->mplsMode = v;
                } else {
                    deactivateMpls(controller);
                    return;
                }
            }
        }
        return;
    }

    if (dev == 0xa6) {
        if (wm->mplsActive) {
            // no response on 0xA6 while active
            sendAck(controller, WM_REPORT_ID_MEMORY_WRITE, 7);
            return;
        }

        sendAck(controller, WM_REPORT_ID_MEMORY_WRITE, 0);

        uint8_t endReg = reg + len - 1;
        if (reg <= 0xfe && endReg >= 0xfe) {
            uint8_t v = data[0xfe - reg];
            if (v == MPLS_MODE_DISABLED || v == MPLS_MODE_NUNCHUK || v == MPLS_MODE_CLASSIC) {
                activateMpls(controller, v);
            }
        }
        return;
    }

    // IR camera and everything else: just accept it
    sendAck(controller, WM_REPORT_ID_MEMORY_WRITE, 0);
}

// Player leds: solid in pro controller mode, blinking in wii remote plus mode
// (blinking only on switch controllers, the others don't support it)
static void applyLeds(Controller* controller)
{
    if (!controller->setPlayerLed) {
        return;
    }

    uint8_t led = controller->wm.ledMask & 0xf;
    if (controller->wm.active && controller->setPlayerLed == controllerSetLed_switch) {
        // switch subcommand 0x30: low nibble = on, high nibble = flashing
        led <<= 4;
    }

    controller->setPlayerLed(controller, led);
}

int WiimotePlus_HandleOutput(Controller* controller, const uint8_t* report, uint16_t len)
{
    WiimotePlusState* wm = &controller->wm;
    // log everything the console sends, in both modes
    wmlogHex(wm->active ? "OUT[wm+]" : "OUT[pro]", report, len);

    // keep track of the player number in both modes
    if (len >= 2 && report[0] == WM_REPORT_ID_LED) {
        wm->ledMask = (report[1] >> 4) & 0xf;
    }

    if (!wm->active || len < 2) {
        return 0;
    }

    switch (report[0]) {
    case WM_REPORT_ID_LED:
        applyLeds(controller);
        sendAck(controller, WM_REPORT_ID_LED, 0);
        return 1;
    case WM_REPORT_ID_REPORT_MODE:
        if (len < 3) {
            return 0;
        }
        DEBUG_PRINT("wm+: reporting mode %x (continuous %d)\n", report[2], report[1] & 0x4);
        controller->dataReportingMode = report[2];
        wm->continuous = (report[1] & 0x4) != 0;
        sendAck(controller, WM_REPORT_ID_REPORT_MODE, 0);
        return 1;
    case WM_REPORT_ID_REQUEST_STATUS:
        sendStatusReport(controller, wm->pendingStatusTicks == 0);
        return 1;
    case WM_REPORT_ID_MEMORY_WRITE: {
        if (len < 7) {
            return 0;
        }
        uint32_t address = (report[1] << 24) | (report[2] << 16) | (report[3] << 8) | report[4];
        handleWrite(controller, address, &report[6], report[5]);
        return 1;
    }
    case WM_REPORT_ID_MEMORY_READ: {
        if (len < 7) {
            return 0;
        }
        uint32_t address = (report[1] << 24) | (report[2] << 16) | (report[3] << 8) | report[4];
        uint16_t size = (report[5] << 8) | report[6];
        handleRead(controller, address, size);
        return 1;
    }
    }

    return 0;
}

/* ------------------------------------------------------------------------- */
/* Input data                                                                */
/* ------------------------------------------------------------------------- */

// Converts a pro axis value (-1140..1140) to the 8 bit calibrated classic range
static uint8_t axisTo8(int16_t v, int invert)
{
    int32_t val = v;
    if (invert) {
        val = -val;
    }
    val = CC_CAL_CENTER + val * CC_CAL_RADIUS / PRO_AXIS_MAX;
    return CLAMP(val, 0, 255);
}

// Builds 6 bytes (format 1) or 8 bytes (format 3) of classic controller data
static uint8_t buildClassicData(const BloopairReportBuffer* m, uint8_t format, uint8_t* out)
{
    // bloopair's internal y axis points down, the classic controller's points up
    uint8_t lx = axisTo8(m->left_stick_x, 0);
    uint8_t ly = axisTo8(m->left_stick_y, 1);
    uint8_t rx = axisTo8(m->right_stick_x, 0);
    uint8_t ry = axisTo8(m->right_stick_y, 1);

    uint32_t b = m->buttons;
    uint8_t lt = (b & BTN(BLOOPAIR_PRO_TRIGGER_L)) ? 0xff : 0;
    uint8_t rt = (b & BTN(BLOOPAIR_PRO_TRIGGER_R)) ? 0xff : 0;

    // buttons are active low
    uint8_t b4 = 0xff, b5 = 0xff;
    if (b & BTN(BLOOPAIR_PRO_BUTTON_RIGHT))  b4 &= ~0x80;
    if (b & BTN(BLOOPAIR_PRO_BUTTON_DOWN))   b4 &= ~0x40;
    if (b & BTN(BLOOPAIR_PRO_TRIGGER_L))     b4 &= ~0x20;
    if (b & BTN(BLOOPAIR_PRO_BUTTON_MINUS))  b4 &= ~0x10;
    if (b & BTN(BLOOPAIR_PRO_BUTTON_HOME))   b4 &= ~0x08;
    if (b & BTN(BLOOPAIR_PRO_BUTTON_PLUS))   b4 &= ~0x04;
    if (b & BTN(BLOOPAIR_PRO_TRIGGER_R))     b4 &= ~0x02;
    if (b & BTN(BLOOPAIR_PRO_TRIGGER_ZL))    b5 &= ~0x80;
    if (b & BTN(BLOOPAIR_PRO_BUTTON_B))      b5 &= ~0x40;
    if (b & BTN(BLOOPAIR_PRO_BUTTON_Y))      b5 &= ~0x20;
    if (b & BTN(BLOOPAIR_PRO_BUTTON_A))      b5 &= ~0x10;
    if (b & BTN(BLOOPAIR_PRO_BUTTON_X))      b5 &= ~0x08;
    if (b & BTN(BLOOPAIR_PRO_TRIGGER_ZR))    b5 &= ~0x04;
    if (b & BTN(BLOOPAIR_PRO_BUTTON_LEFT))   b5 &= ~0x02;
    if (b & BTN(BLOOPAIR_PRO_BUTTON_UP))     b5 &= ~0x01;

    if (format == 3) {
        out[0] = lx; out[1] = rx; out[2] = ly; out[3] = ry;
        out[4] = lt; out[5] = rt; out[6] = b4; out[7] = b5;
        return 8;
    }

    uint8_t lx6 = lx >> 2, ly6 = ly >> 2;
    uint8_t rx5 = rx >> 3, ry5 = ry >> 3;
    uint8_t lt5 = lt >> 3, rt5 = rt >> 3;

    out[0] = ((rx5 & 0x18) << 3) | (lx6 & 0x3f);
    out[1] = ((rx5 & 0x06) << 5) | (ly6 & 0x3f);
    out[2] = ((rx5 & 0x01) << 7) | ((lt5 & 0x18) << 2) | (ry5 & 0x1f);
    out[3] = ((lt5 & 0x07) << 5) | (rt5 & 0x1f);
    out[4] = b4;
    out[5] = b5;
    return 6;
}

// Converts an angular velocity (~16 units per deg/s) to a 14 bit M+ value
static uint16_t gyroToMpls(int32_t rate, uint8_t* slow)
{
    // With the calibration in wiimote_plus_consts.h:
    //   slow mode: 4352 counts per 270 deg/s  (~16.12 counts per deg/s)
    //   fast mode: 4352 counts per 1200 deg/s (~3.63 counts per deg/s)
    int32_t v = rate + (rate >> 7); // * ~1.0078
    if (v > -8000 && v < 8000) {
        *slow = 1;
    } else {
        *slow = 0;
        v = rate * 29 / 128; // * ~0.2266
    }
    v += 0x2000;
    return CLAMP(v, 0, 0x3fff);
}

static void buildMplsData(Controller* controller, uint8_t* out)
{
    // Controller motion is in SDL convention: x = right, y = up, z = towards the player.
    // The Wii Remote's frame is x = right, y = forward (towards the screen), z = up.
    // The M+ reports pitch (around x), roll (around y) and yaw (around z).
    WiimotePlusState* wm = &controller->wm;

    // Track the gyro's zero offset while the controller is held still, so a resting
    // controller doesn't drift. The offset of a real controller can be several deg/s, so
    // "still" means: steady readings (little change between samples) for a third of a second,
    // within ~7 deg/s of the current estimate.
    int32_t g[3];
    int32_t delta = 0;
    int near = 1;
    for (int i = 0; i < 3; i++) {
        int32_t d = controller->gyro[i] - wm->prevGyro[i];
        delta += d < 0 ? -d : d;
        wm->prevGyro[i] = controller->gyro[i];

        g[i] = controller->gyro[i] - (wm->gyroBias[i] >> 8);
        if (g[i] > 120 || g[i] < -120) {
            near = 0;
        }
    }
    if (near && delta <= 30) {
        if (wm->stillTicks < 255) {
            wm->stillTicks++;
        }
    } else {
        wm->stillTicks = 0;
    }
    if (wm->stillTicks >= 30) {
        for (int i = 0; i < 3; i++) {
            wm->gyroBias[i] += g[i] * 2; // 1/128 per tick, bias is stored << 8
            g[i] = controller->gyro[i] - (wm->gyroBias[i] >> 8);
        }
    }

    int32_t pitch = -g[0];
    int32_t yaw   = g[1];
    // Pitch, roll and the accelerometer's x/forward axes are all flipped together (the sensor frame
    // is turned 180 degrees around the vertical axis), the game fuses gyro and accelerometer so
    // they have to agree. Found by testing in Splatoon.
    int32_t roll  = g[2];

    uint8_t ps, rs, ys;
    uint16_t p = gyroToMpls(pitch, &ps);
    uint16_t r = gyroToMpls(roll, &rs);
    uint16_t y = gyroToMpls(yaw, &ys);

    int extConnected = wm->mplsMode != MPLS_MODE_DISABLED;

    out[0] = y & 0xff;
    out[1] = r & 0xff;
    out[2] = p & 0xff;
    out[3] = (((y >> 8) & 0x3f) << 2) | (ys << 1) | ps;
    out[4] = (((r >> 8) & 0x3f) << 2) | (rs << 1) | (extConnected ? 1 : 0);
    out[5] = (((p >> 8) & 0x3f) << 2) | 0x02; // 0x02 = this is M+ data
}

static void buildAccel(Controller* controller, uint8_t* acc, uint16_t* coreLsb)
{
    // 4096 units per g in, 10 bit wiimote values out (~104 counts per g, zero at 512)
    // sensor frame turned 180 degrees around the forward axis (x and z flip), confirmed in Splatoon
    // x and forward (y) are flipped compared to the controller's own axes, found by testing in Splatoon
    int32_t ax = -controller->accel[0];
    int32_t ay = controller->accel[2];
    int32_t az = controller->accel[1];
    if (!controller->hasMotion) {
        ax = 0; ay = 0; az = 4096;
    }

    int32_t x = CLAMP(512 + ax * 13 / 512, 0, 1023);
    int32_t y = CLAMP(512 + ay * 13 / 512, 0, 1023);
    int32_t z = CLAMP(512 + az * 13 / 512, 0, 1023);

    acc[0] = x >> 2;
    acc[1] = y >> 2;
    acc[2] = z >> 2;

    // low bits are stored in unused bits of the core buttons
    *coreLsb = ((x & 0x3) << 13) | (((y >> 1) & 1) << 5) | (((z >> 1) & 1) << 6);
}

// Splatoon's hidden motion control mode is unlocked with: hold D-pad down + B, press ZL + ZR,
// then press "2" on the Wii Remote. While the macro runs, the console is sent that sequence
// instead of the real buttons. Variant 0 keeps down + B held while "2" is pressed, variant 1
// lets go of everything first.
#define MACRO_TICKS TICKS_MS(1700)

static void applyMacro(WiimotePlusState* wm, BloopairReportBuffer* mapped)
{
    uint16_t t = wm->macroTicks;
    if (!t) {
        return;
    }

    const uint32_t hold = BTN(BLOOPAIR_PRO_BUTTON_DOWN) | BTN(BLOOPAIR_PRO_BUTTON_B);
    const uint32_t zz = BTN(BLOOPAIR_PRO_TRIGGER_ZL) | BTN(BLOOPAIR_PRO_TRIGGER_ZR);
    const uint32_t two = BTN(BLOOPAIR_PRO_BUTTON_STICK_R);

    uint32_t b;
    if (t < TICKS_MS(600)) {
        b = hold;
    } else if (t < TICKS_MS(900)) {
        b = hold | zz;
    } else if (t < TICKS_MS(1200)) {
        b = wm->macroVariant ? 0 : hold;
    } else {
        b = (wm->macroVariant ? 0 : hold) | two;
    }

    mapped->buttons = b;
}

static void sendInput(Controller* controller)
{
    WiimotePlusState* wm = &controller->wm;

    BloopairReportBuffer mapped;
    mapControllerInput(controller, &controller->reportBuffer, &mapped);
    applyMacro(wm, &mapped);

    // extension data
    uint8_t ext[21];
    memset(ext, 0, sizeof(ext));

    if (wm->mplsActive) {
        wm->mplsFrame ^= 1;
        if (wm->mplsMode == MPLS_MODE_CLASSIC && !wm->mplsFrame) {
            // classic controller data passed through the M+
            buildClassicData(&mapped, 1, ext);
            // the M+ drops the LSB of the left stick axes to make room for d-pad up/left
            ext[0] = (ext[0] & ~1) | (ext[5] & 1);
            ext[1] = (ext[1] & ~1) | ((ext[5] >> 1) & 1);
            ext[4] |= 0x01; // extension connected
            ext[5] &= ~0x03; // not M+ data
        } else {
            buildMplsData(controller, ext);
        }
    } else {
        uint8_t extLen = buildClassicData(&mapped, wm->classicFormat, ext);
        // the rest of the extension bytes read as 0xff on a classic controller
        memset(ext + extLen, 0xff, sizeof(ext) - extLen);
    }

    uint8_t acc[3];
    uint16_t accLsb;
    buildAccel(controller, acc, &accLsb);

    uint16_t buttons = buildCoreButtons(&mapped);
    if (buttons != wm->lastCoreButtons) {
        wm->lastCoreButtons = buttons;
        wmlog("wii remote buttons: 1=%d 2=%d", (buttons & CORE_ONE) != 0, (buttons & CORE_TWO) != 0);
    }
    uint16_t core = buttons | accLsb;

    uint8_t rep[22];
    memset(rep, 0, sizeof(rep));
    uint8_t mode = controller->dataReportingMode;
    rep[0] = mode;
    uint8_t pos = 1;

    uint8_t hasCore = mode != 0x3d;
    uint8_t hasAccel = (mode == 0x31 || mode == 0x33 || mode == 0x35 || mode == 0x37);
    uint8_t irLen = (mode == 0x33) ? 12 : (mode == 0x36 || mode == 0x37) ? 10 : 0;
    uint8_t extBytes;
    switch (mode) {
    case 0x30: case 0x31: case 0x33: extBytes = 0;  break;
    case 0x32: extBytes = 8;  break;
    case 0x34: extBytes = 19; break;
    case 0x35: extBytes = 16; break;
    case 0x36: extBytes = 9;  break;
    case 0x37: extBytes = 6;  break;
    case 0x3d: extBytes = 21; break;
    default:
        // interleaved modes (0x3e/0x3f) aren't supported
        return;
    }

    if (hasCore) {
        rep[pos++] = core >> 8;
        rep[pos++] = core & 0xff;
    }
    if (hasAccel) {
        memcpy(&rep[pos], acc, 3);
        pos += 3;
    }
    if (irLen) {
        // no IR points visible
        memset(&rep[pos], 0xff, irLen);
        pos += irLen;
    }
    if (extBytes) {
        if (!wm->mplsActive && wm->extEncrypted) {
            wiimoteEncrypt(&controller->cryptoState, ext, ext, 0, extBytes);
        }
        memcpy(&rep[pos], ext, extBytes);
        pos += extBytes;
    }

    // log a few consecutive reports every ~2 seconds (to see both M+ and classic frames)
    static uint16_t sampleCounter = 0;
    if ((sampleCounter++ % 200) < 3) {
        wmlog("gyro raw %d %d %d accel %d %d %d", controller->gyro[0], controller->gyro[1], controller->gyro[2],
            controller->accel[0], controller->accel[1], controller->accel[2]);
        wmlogHex("IN", rep, pos);
    }

    sendInputData(controller->handle, rep, pos);
}

/* ------------------------------------------------------------------------- */
/* Mode handling                                                             */
/* ------------------------------------------------------------------------- */

static void applyDeviceName(Controller* controller, int wiiRemotePlus);

static void setMode(Controller* controller, int enabled)
{
    WiimotePlusState* wm = &controller->wm;

    DEBUG_PRINT("wm+: %s Wii Remote Plus mode\n", enabled ? "enabling" : "disabling");
    wmlog("mode %s (hasMotion %d)", enabled ? "WII REMOTE PLUS" : "PRO CONTROLLER", controller->hasMotion);

    uint8_t ledMask = wm->ledMask;
    memset(wm, 0, sizeof(*wm));
    wm->ledMask = ledMask;
    wm->classicFormat = 1;
    wm->active = enabled;

    rememberBda(controller->bda, enabled);
    saveModes();

    // takes effect the next time the controller connects
    applyDeviceName(controller, enabled);

    // Extension key / encryption state of the old extension is no longer valid
    memset(controller->extensionKey, 0, sizeof(controller->extensionKey));
    memset(&controller->cryptoState, 0, sizeof(controller->cryptoState));

    // Make padscore re-detect the "extension" (pro controller <-> classic controller)
    controller->dataReportingMode = 0;
    uint8_t status[7] = { WM_REPORT_ID_STATUS, 0, 0, (ledMask & 0xf) << 4, 0, 0, 0xff };
    sendInputData(controller->handle, status, sizeof(status));
    wm->pendingStatusTicks = EXT_REPLUG_TICKS;

    // leds: blinking = wii remote plus, solid = pro controller
    applyLeds(controller);

    // rumble: two short buzzes = wii remote plus, one long buzz = pro controller
    wm->rumbleDouble = enabled;
    wm->rumbleTicks = enabled ? FEEDBACK_DOUBLE_TICKS : FEEDBACK_LONG_TICKS;
    wm->rumbleOn = 0;
}

// The bluetooth name the console sees on connect. A real Wii Remote Plus is "-TR",
// bloopair registers all its controllers as a Wii U Pro Controller ("-UC").
static void applyDeviceName(Controller* controller, int wiiRemotePlus)
{
    WUDDevInfo* info = WUDiGetDevInfo(controller->bda);
    if (!info) {
        wmlog("no WUD device info, name unchanged");
        return;
    }

    // only touch names bloopair registered itself
    if (memcmp(info->name, "Nintendo RVL-CNT-01-", 20) != 0) {
        wmlog("device name '%s' left alone", info->name);
        return;
    }

    info->name[20] = wiiRemotePlus ? 'T' : 'U';
    info->name[21] = wiiRemotePlus ? 'R' : 'C';
    info->name[22] = '\0';
    wmlog("device name now '%s'", info->name);
}

void WiimotePlus_OnInit(Controller* controller)
{
    loadModes();
    wmlog("controller %d connected, type %02x, remembered wii remote mode %d", controller->handle, controller->type,
        findKnownBda(controller->bda) >= 0);

    loadModes();

    memset(&controller->wm, 0, sizeof(controller->wm));
    controller->wm.classicFormat = 1;
    controller->wm.ledMask = 1;

    if (findKnownBda(controller->bda) >= 0) {
        controller->wm.active = 1;
    }

    // this runs before the console is told about the connection,
    // so the console sees the name matching the current mode
    applyDeviceName(controller, controller->wm.active);
}

int WiimotePlus_Tick(Controller* controller)
{
    WiimotePlusState* wm = &controller->wm;

    // mode feedback rumble
    if (wm->rumbleTicks && controller->rumble) {
        uint16_t t = --wm->rumbleTicks;
        uint8_t on;
        if (t == 0) {
            on = 0;
        } else if (wm->rumbleDouble) {
            // on 130ms, off 120ms, on 140ms
            on = (t >= TICKS_MS(270)) || (t < TICKS_MS(150));
        } else {
            on = 1;
        }
        if (on != wm->rumbleOn || t == 0) {
            wm->rumbleOn = on;
            controller->rumble(controller, on);
        }
    }

    // mode toggle combo: Minus + L3 + R3 held for a second
    if (controller->isReady && controller->mapping && (controller->hasMotion || wm->active)) {
        BloopairReportBuffer mapped;
        mapControllerInput(controller, &controller->reportBuffer, &mapped);

        const uint32_t combo = BTN(BLOOPAIR_PRO_BUTTON_MINUS) | BTN(BLOOPAIR_PRO_BUTTON_STICK_L) | BTN(BLOOPAIR_PRO_BUTTON_STICK_R);
        if ((mapped.buttons & combo) == combo) {
            if (!wm->comboLatched && ++wm->comboTicks >= COMBO_HOLD_TICKS) {
                wm->comboLatched = 1;
                wm->comboTicks = 0;
                setMode(controller, !wm->active);
                // comboLatched gets cleared by setMode's memset, set it again
                wm->comboLatched = 1;
            }
        } else {
            wm->comboTicks = 0;
            wm->comboLatched = 0;
        }
    }

    // Dojo code macro: Plus + Minus held for a second (only in Wii Remote Plus mode)
    if (wm->macroTicks) {
        if (++wm->macroTicks >= MACRO_TICKS) {
            wm->macroTicks = 0;
        }
    }
    if (controller->isReady && controller->mapping && wm->active) {
        BloopairReportBuffer mapped;
        mapControllerInput(controller, &controller->reportBuffer, &mapped);

        const uint32_t macroCombo = BTN(BLOOPAIR_PRO_BUTTON_PLUS) | BTN(BLOOPAIR_PRO_BUTTON_MINUS);
        if ((mapped.buttons & macroCombo) == macroCombo) {
            if (!wm->macroLatched && !wm->macroTicks && ++wm->macroHoldTicks >= COMBO_HOLD_TICKS) {
                wm->macroLatched = 1;
                wm->macroHoldTicks = 0;
                // alternate between the two variants on every run
                static uint8_t macroRuns = 0;
                wm->macroVariant = macroRuns++ & 1;
                wm->macroTicks = 1;
                // short buzz to confirm
                wm->rumbleDouble = 0;
                wm->rumbleOn = 0;
                wm->rumbleTicks = TICKS_MS(120);
            }
        } else {
            wm->macroHoldTicks = 0;
            wm->macroLatched = 0;
        }
    }

    // delayed "extension connected" status report after a (simulated) extension change
    if (wm->pendingStatusTicks && --wm->pendingStatusTicks == 0) {
        sendStatusReport(controller, 1);
    }

    if (!wm->active) {
        return 0;
    }

    // MotionPlus challenge progress
    if (wm->mplsActive && wm->challengeTimer && --wm->challengeTimer == 0) {
        switch (wm->challengeState) {
        case CHALLENGE_ACTIVATING:
            // games give the M+ plenty of time to prepare x, but it must not be ready immediately
            wm->challengeState = CHALLENGE_PREPARING_X;
            wm->challengeTimer = TICKS_MS(500);
            break;
        case CHALLENGE_PREPARING_X:
            wm->challengeState = CHALLENGE_PARAM_X_READY;
            break;
        case CHALLENGE_PREPARING_Y:
            wm->challengeState = CHALLENGE_PARAM_Y_READY;
            break;
        }
        wmlog("challenge state %02x", wm->challengeState);
    }

    if (controller->isReady && controller->dataReportingMode >= 0x30 && wm->pendingStatusTicks == 0) {
        sendInput(controller);
    }

    return 1;
}
