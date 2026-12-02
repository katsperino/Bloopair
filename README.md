![Banner](Bloopair.png?raw=true)
> **This is an unofficial fork of [GaryOderNichts/Bloopair](https://github.com/GaryOderNichts/Bloopair)**
> that adds an experimental **Wii Remote Plus mode**: your controller's gyro can be used for motion aiming in
> games that support a Wii Remote Plus with a Classic Controller, for example the TV player's motion controls in
> Splatoon's Battle Dojo. See [Wii Remote Plus mode](#wii-remote-plus-mode-gyro-aiming--unofficial-fork).
> Everything else is unchanged Bloopair. Not affiliated with or endorsed by the Bloopair author.
> Tested with a Nintendo Switch Pro Controller and Splatoon 1 only.

# Bloopair
Bloopair allows connecting controllers from other consoles like native Wii U Pro Controllers on the Wii U.  
It temporarily applies patches to the IOS-PAD module responsible for Bluetooth controller connections.


## Installation
- Download and extract the latest .zip from the [releases page](https://github.com/GaryOderNichts/Bloopair/releases).
- Copy the `30_bloopair.rpx` from the .zip file to the `modules/setup/` folder of your target environment on the SD Card.  
  This would be `wiiu/environments/aroma/modules/setup/` for Aroma.
- Copy the `wiiu` folder from the .zip and copy it to the root of your SD Card.  
  If you're using aroma you can delete the `Koopair.rpx` in the `wiiu/apps` folder and use the .wuhb instead.

Make sure you're using Aroma or Tiramisu. Follow https://wiiu.hacks.guide/#/ to setup Aroma.

## Usage
- Once you're booted into Aroma or Tiramisu and are in the Wii U menu, press the SYNC button on your console and controller.
- Wait until the Controller is connected.

If a controller had been paired in the past, simply turn it on again and it should reconnect.

## Wii Remote Plus mode (gyro aiming) — unofficial fork
This fork adds an experimental mode that makes a controller with a gyroscope show up as a
**Wii Remote Plus (with built-in MotionPlus) and a Classic Controller Pro attached**.
Games that read MotionPlus data from a Wii Remote Plus + Classic Controller can then use
your controller's gyro, for example Splatoon's hidden Battle Dojo motion controls for the TV player.

Supported controllers: DualSense / DualSense Edge, DualShock 4, Switch Pro Controller and Joy-Cons.

**Toggle:** hold `Minus + left stick click + right stick click` (in the Pro Controller button layout;
on a DualSense that's Create + L3 + R3) for one second. Two short buzzes = Wii Remote Plus mode, one long buzz = back to Pro Controller mode.
The mode is remembered for that controller, also after restarting the console
(stored in `sd:/wiiu/bloopair/wmplus_mode.bin`), so you only have to switch once.

**After switching the first time, turn the controller off and on again.** The console only checks for a MotionPlus
when a controller connects, and in Wii Remote Plus mode the controller then also connects under the
Bluetooth name of a real Wii Remote Plus (`Nintendo RVL-CNT-01-TR`), which the console needs before it
will turn on the MotionPlus. The name is only changed in memory, no re-pairing needed.

Games that need a real Wii U Pro Controller don't work with a controller in this mode, so switch back with the
same combo for those.

In Wii Remote Plus mode:
- Buttons and sticks are reported through the emulated Classic Controller (same layout as the Pro Controller).
- Left stick click = Wii Remote **1**, right stick click (or DualSense/DualShock touchpad click) = Wii Remote **2**.
- The gyro is reported through the emulated MotionPlus, the accelerometer through the Wii Remote.
- Gyro drift is compensated automatically while the controller is held still.

### Splatoon Battle Dojo with gyro
1. Switch your controller to Wii Remote Plus mode and reconnect it (see above, only needed once).
2. In Battle Dojo, on the controller selection screen, hold `Plus + Minus` for one second. The controller buzzes
   briefly and enters the whole code for you (hold D-pad down + B, press ZL + ZR, then Wii Remote "2").
   If nothing happens, try again: every second run uses a slightly different timing for the last press.
   You can also do it by hand: hold D-pad down + B, press ZR and ZL, then press right stick click (Wii Remote "2").
3. The axis directions and accelerometer orientation were tuned by hand with a Switch Pro Controller in Splatoon. Other controllers may need different signs (see `buildMplsData` / `buildAccel` in `wiimote_plus.c`).

Debug logging of the Wii Remote protocol to `sd:/wiiu/bloopair/wmplus.txt` can be enabled by building with `-DWMPLUS_LOG`.

The MotionPlus emulation is based on Dolphin's emulated MotionPlus (including its answers to the
MotionPlus "challenge"). This mode hasn't been tested on every game, so expect rough edges.

## Koopair
Koopair is the Bloopair companion app which comes with Bloopair.  

<img src="https://i.imgur.com/w4CaDXL.png" width="23%"></img> <img src="https://i.imgur.com/ugzZorg.png" width="23%"></img> <img src="https://i.imgur.com/Zf3XoBZ.png" width="23%"></img> <img src="https://i.imgur.com/VUnR3S8.png" width="23%"></img>
<img src="https://i.imgur.com/E4CqggT.png" width="23%"></img> <img src="https://i.imgur.com/eaych2U.png" width="23%"></img> <img src="https://i.imgur.com/CFLP3WL.png" width="23%"></img> <img src="https://i.imgur.com/7GbLf2P.png" width="23%"></img>

