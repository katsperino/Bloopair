/*
 *   Wii Remote Plus emulation for Bloopair
 *
 *   Makes a controller with a gyroscope show up to the Wii U as a
 *   Wii Remote Plus (built-in MotionPlus) with a Classic Controller Pro
 *   attached. Games that support Wii Remote Plus + Classic Controller
 *   (like Splatoon's Battle Dojo motion controls) can then use the
 *   controller's gyro.
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 2 of the License, or
 *   (at your option) any later version.
 */

#pragma once

#include <stdint.h>

typedef struct {
    // Is this controller currently emulating a Wii Remote Plus + Classic Controller?
    uint8_t active;
    // Is the (emulated) MotionPlus activated?
    uint8_t mplsActive;
    // MotionPlus passthrough mode (0x04 = none, 0x05 = nunchuk, 0x07 = classic)
    uint8_t mplsMode;
    // Is the classic controller extension encrypted?
    uint8_t extEncrypted;
    // Was the encryption register (0xF0) written since the extension was (re)plugged?
    uint8_t f0Written;
    // Classic controller data format (1 = default 6 bytes, 3 = 8 bytes)
    uint8_t classicFormat;
    // MotionPlus "challenge" state (register 0xF7) and type (register 0xF1)
    uint8_t challengeState;
    uint8_t challengeType;
    // Ticks (10ms) until the challenge state advances
    uint16_t challengeTimer;
    // Ticks until an "extension connected" status report is sent (0 = none pending)
    uint8_t pendingStatusTicks;
    // Alternates between MotionPlus and extension frames
    uint8_t mplsFrame;
    // Ticks the mode-toggle combo has been held for
    uint16_t comboTicks;
    // Combo needs to be released before it can trigger again
    uint8_t comboLatched;
    // Ticks until the confirmation rumble is stopped
    uint8_t rumbleTicks;
    // Diagnostic: was the challenge read already logged
    uint8_t challengeReadPulsed;
    // Mode feedback rumble: double buzz pattern, current motor state
    uint8_t rumbleDouble;
    uint8_t rumbleOn;
    // Diagnostic: last logged wii remote buttons
    uint16_t lastCoreButtons;
    // Last LED mask set by the console
    uint8_t ledMask;
    // Was the reporting mode set to continuous
    uint8_t continuous;
    // Estimated gyro drift (fixed point, 8 fractional bits)
    int32_t gyroBias[3];
    int16_t prevGyro[3];
    uint8_t stillTicks;
    // Dojo code macro
    uint16_t macroTicks;
    uint16_t macroHoldTicks;
    uint8_t macroLatched;
    uint8_t macroVariant;
} WiimotePlusState;

typedef struct Controller Controller;

// Called every report tick (10ms) for every initialized controller.
// Returns 1 if the controller is in Wii Remote Plus mode (and the regular pro controller report must not be sent).
int WiimotePlus_Tick(Controller* controller);

// Handles an output report from padscore. Returns 1 if the report was handled.
int WiimotePlus_HandleOutput(Controller* controller, const uint8_t* report, uint16_t len);

// Called when a controller was (re)initialized, restores the mode for known controllers.
void WiimotePlus_OnInit(Controller* controller);

// Does this controller type support Wii Remote Plus emulation (has a gyro)?
int WiimotePlus_IsSupported(Controller* controller);
