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

## Features
- Connect up to 7 controllers wirelessly via Bluetooth
- Rumble support
- Battery levels
- Button and stick remapping (only for Bloopair controllers)

## Supported controllers
- Nintendo Switch Pro Controller
- Nintendo Switch Joy-Con
- Nintendo Switch Online SNES / N64 Controller
- Nintendo Switch 2 Pro Controller
- Nintendo Switch 2 Joy-Con
- Nintendo Switch 2 Gamecube Controller
- Microsoft Xbox One S/X Controller  
- Microsoft Xbox Series S/X Controller
- Sony DualShock 3 Controller  
To pair a DualShock 3 to the console, see the [Pairing a DualShock 3](#pairing-a-dualshock-3) section.
- Sony DualShock 4 Controller
- Sony DualSense Controller
- Google Stadia Controller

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
On Switch controllers the player LED blinks while in Wii Remote Plus mode and is solid in Pro Controller mode.
The mode is remembered for that controller until the console is turned off.

**After switching, turn the controller off and on again.** The console only checks for a MotionPlus
when a controller connects, and in Wii Remote Plus mode the controller then also connects under the
Bluetooth name of a real Wii Remote Plus (`Nintendo RVL-CNT-01-TR`), which the console needs before it
will turn on the MotionPlus. The name is only changed in memory, no re-pairing needed.

In Wii Remote Plus mode:
- Buttons and sticks are reported through the emulated Classic Controller (same layout as the Pro Controller).
- Left stick click = Wii Remote **1**, right stick click (or DualSense/DualShock touchpad click) = Wii Remote **2**.
- The gyro is reported through the emulated MotionPlus, the accelerometer through the Wii Remote.
- Gyro drift is compensated automatically while the controller is held still.

### Splatoon Battle Dojo with gyro
1. Switch your controller to Wii Remote Plus mode and reconnect it (see above).
2. In Battle Dojo, on the controller selection screen: hold D-pad down, hold B, then press ZR and ZL.
3. Press right stick click (Wii Remote "2") to turn on motion controls.
4. The axis directions and accelerometer orientation were tuned by hand with a Switch Pro Controller in Splatoon. Other controllers may need different signs (see `buildMplsData` / `buildAccel` in `wiimote_plus.c`).

Debug logging of the Wii Remote protocol to `sd:/wiiu/bloopair/wmplus.txt` can be enabled by building with `-DWMPLUS_LOG`.

The MotionPlus emulation is based on Dolphin's emulated MotionPlus (including its answers to the
MotionPlus "challenge"). This mode hasn't been tested on every game, so expect rough edges.

## Koopair
Koopair is the Bloopair companion app which comes with Bloopair.  

<img src="https://i.imgur.com/w4CaDXL.png" width="23%"></img> <img src="https://i.imgur.com/ugzZorg.png" width="23%"></img> <img src="https://i.imgur.com/Zf3XoBZ.png" width="23%"></img> <img src="https://i.imgur.com/VUnR3S8.png" width="23%"></img>
<img src="https://i.imgur.com/E4CqggT.png" width="23%"></img> <img src="https://i.imgur.com/eaych2U.png" width="23%"></img> <img src="https://i.imgur.com/CFLP3WL.png" width="23%"></img> <img src="https://i.imgur.com/7GbLf2P.png" width="23%"></img>

Koopair supports:
- Testing connected controllers
- Creating mappings for buttons and sticks
- Editing controller options
- Managing configuration files
- Pairing DualShock 3 controllers

## Pairing a DualShock 3
The DualShock 3 needs to be paired using a USB cable. After the initial pairing it can be used like any other wireless Bluetooth controller.  
- Open Koopair from the Wii U menu or Homebrew Launcher. Now open the "Controller Pairing" option on the menu.
- Connect the DualShock 3 using a USB cable to the front or back ports of the console.
- The screen will say "Successfully paired controller!" once the controller has been successfully paired.  
You can now remove the USB cable from the controller. Press the PS button to connect it to the console.
- Press the HOME button to exit.

The DualShock 3 is now ready to use with the console.

## FAQ / Troubleshooting

**My controller doesn't pair to the console**  
Make sure Bloopair is running and both the console and the controller are in SYNC mode.  
Also make sure the controller is on the supported list.  
Wait for about a minute, and if nothing happens restart your console and redo the process.  
You can also try [clearing controller syncs](https://en-americas-support.nintendo.com/app/answers/detail/a_id/1705/~/how-to-clear-all-syncs).

**Will you add support for controller xyz?**  
Possibly, I've for now added support for all the controllers I currently own. Maybe I can get a few more controllers which I could add support for.  
Pull requests for different controllers are always welcome.

**Where are configuration files stored?**
Bloopair loads configuration files from the `wiiu/bloopair` folder on your SD Card.  
This means configurations work across multiple environments.

**Where are device pairings stored?**
Starting with Bloopair v1.1.0 pairings are stored in the `wiiu/bloopair/devices` folder on your SD Card.  
See the [wiki](https://github.com/GaryOderNichts/Bloopair/wiki/SD-Card-Pairing-Information) for more information about this format.

## How it works
Bloopair will patch the IOSU's IOS-PAD module in memory. It will make sure any bluetooth peripheral can be paired to the console.  
Once paired and connected it will convert received HID reports to the Pro Controller HID report format, which padscore expects.

## Project structure
```
Bloopair
├── dist            - Used for creating distributable packages.
├── ios             - Bloopair IOSU patches.
│   ├── ios_kernel  - Kernel patches used for setting up Bloopair.
│   ├── ios_pad     - Core Bloopair patches.
│   └── ios_usb     - Patches used to recover from IOS exploit done by loader.
├── koopair         - Bloopair companion app.
├── libbloopair     - Library to communicate with Bloopair IPC.
├── loader          - Setup module which loads Bloopair.
└── third_party     - Third-party content included in Bloopair.
```

## Building
Install devkitPPC, devkitARM and wut.

**Koopair dependencies**  
Koopair additionally requires the following packages:
- wiiu-sdl2
- wiiu-sdl2_gfx
- wiiu-sdl2_ttf
- wiiu-sdl2_image

Run `make`.
