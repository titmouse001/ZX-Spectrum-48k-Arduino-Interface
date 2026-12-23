# ZX Spectrum 48K MicroSD Game Loader Interface with AY Sound
<div style="float:left;margin:0 10px 10px 0" markdown="1">
<img src="/Documents/Pictures0.32/20261212_131741.png" width="24%" >
<img src="/Documents/Pictures0.32/20261212_131950.png" width="24%" >
<img src="/Documents/Pictures0.32/20261212_131850.png" width="24%" >
<img src="/Documents/Pictures0.32/20261212_131931.png" width="24%">
<div>

This is an Arduino-based ZX Spectrum 48K game loader interface. It loads the following from a microSD card (FAT or FAT32) with long file name support:
- **SNA** - Load & Save 48K Snapshots
- **Z80** - Load ver1/2/3 48K snapshots
- **SCR** - View & Take screenshots
- **TXT** - Read ASCII text files
- **AY** - Play AY music files, including multi-tune collections
- **PSG** - Play raw PSG register music files
- **BMP** - View 1-bit monochrome BMP images (256x192)

The interface displays an on-screen menu that can be navigated via Spectrum keyboard or joystick.
Supports both Kempston joystick and Mega Drive controller, the controller allows a 2nd fire button to be used as jump.
For compatibility, the interface can also start up in the standard Spectrum ROM by holding down the menu or fire2 button during power-up.

### Arduino Nano
This project uses a standard Arduino Nano (ATmega328P) rather than a more powerful microcontroller. For me the challenge is seeing just how much functionality can be squeezed out of such a modest device! 
- Processor: 8-bit AVR ATmega328P @ 16 MHz
- Flash memory: 32 KB (2 KB used by the bootloader)
- SRAM: Just 2 KB!
- EEPROM: 1 KB

### Get Gerbers here [Download Gerber Files](/Documents/Gerbers/)
- **PCB Gerbers (Latest v3.1):** 
  - **PCB Gerbers (v3.2 - In Testing, Not Yet Released):** Currently in development to reduce the overall PCB IC count.
- **PCB Gerbers (v2.60):** Simpler to build than rev 3.1, as it does not include AY-3-8912 sound support.
  
### AY-3-8912 PSG Sound Support
The latest PCB revision now includes an AY-3-8912 Programmable Sound Generator (PSG), bringing AY music playback to the 48K interface.

Features include:

- **AY music playback** - Play `.ay` music files directly from the microSD card.
- **Multi-tune support** - AY files containing multiple tunes display an additional selection menu. Use Q/A to select the tune number and Enter to start playback.
- **Single-tune playback** - Files containing a single tune automatically start playing.
- **Raw PSG register playback** - Play music stored as raw PSG register data.
- **SNA saving** - AY music can also be saved back as an `.sna` file.

#### Mixed Audio Output

The new PCB includes a 3.5 mm audio jack providing mixed audio output.

The sound is made up of:

- Three audio channels from the AY-3-8910 PSG.
- The original ZX Spectrum beeper channel.

The beeper is mixed into the output at the correct relative volume level to accompany the AY sound, allowing both the original Spectrum beeper and AY music to be heard together.

#### Playing AY Games on a 48K Spectrum

With the addition of the AY-3-8910, games supporting AY sound can now be played through the game interface, with audio available from the 3.5 mm jack.

Some dual games written for the 48k/128K Spectrum may require patching before AY sound will work correctly on a 48K machine. This is because many games do not actually detect the presence of an AY chip. Instead, they cheat by checking a particular byte or signature in the Spectrum ROM. So they may not recognise the AY hardware even when it is physically present.

A collection of patched games is available here:
http://zxspectrum48.i-demo.pl/48K_AY_games.html

### BMP Image Viewer

The game card interface now supports viewing monochrome BMP images directly from the microSD card.
BMP files must be: 1-bit black and white image with a resolution of 256×192 pixels.

### In-Depth RAM Test

The latest PCB also includes an in-depth RAM testing facility.

The RAM test can be started using the new PCB switch. Alternatively, hold down the PCB button for approximately five seconds during power-on to rub the RAM test.

### Updated PCB Hardware

The latest PCB revision (V3.1) incorporates:

- AY-3-8912 PSG chip.
- 3.5 mm audio output jack.
- Updated audio mixing circuitry.
- New RAM test switch.

### In-game pause menu

Pressing the PCB button while playing a game takes you to the in-game pause menu screen.

Currently it supports:

- **Resume** - Back to playing the game
- **Save** - Save game state to snapshot file
- **SloMo** - Slowdown gameplay
- **Poke** - Enter game cheats
- **Screenshot** - Saves to the "/Shots" folder
- **Memory Viewer** - Inspect memory contents
- **Exit** - Return to the main menu

<img src="/Documents/Pictures0.22/IngamePausedMenu.png" width="35%" alt="In-Game Pause Menu">

#### Ver 0.22 of the Hardware Design (before AY was added)
<img src="/Documents/Pictures0.22/Cartv2.2.png" width="35%">


#### Ver 0.21 - with 90° cartridge design
<div style="float:left;margin:0 10px 10px 0" markdown="1">
<img src="/Documents/Pictures0.21/20250823_105518.jpg" width="24%" >
<img src="/Documents/Pictures0.21/20250823_103559.jpg" width="24%" >
<img src="/Documents/Pictures0.21/20250823_103330.jpg" width="24%" >
<img src="/Documents/Pictures0.21/20250714_210834.jpg" width="24%">
<div>

### Interface Features
<img align="right" src="/Documents/Pictures0.14/Robocop_screenshot.jpg" width="26%" >
<img align="right" src="/Documents/Pictures0.14/Robocop_fileSelector.jpg" width="32%" >

The interface loads games from a microSD card in about a second, using a slot at the back.
Games can be in **.sna** or **.z80** format and stored either in folders or in the root directory of a FAT or FAT32 formatted SD card.

The built-in browser displays 24 titles per page on the ZX Spectrum screen. Navigation is done with Q/A and Enter or with a Kempston joystick. If you enter multiple nested folders, the top menu option [/] will take you back to the root from any directory depth (note: there is no back to parent-folder option due to memory limits or the Arduino Nano).  Pressing the menu button during a game returns you to the game browser.

The browser can also open **.scr** Spectrum screen files and **.txt** text files. These can be exited with the Enter key. 

## PCB Design (Ver 2.60 Schematic)
<img src="Documents/Schematic/Schematic_v2.60_ZX-Spectrum-48k-Arduino-Interface-Game-Loader-2026-10-16.png" alt="Circuit Diagram" >

    NOTE: To free up a pin, I removed the Arduino line used to reset the Z80 (/RESET).  Because of this, 
    the Z80 and the Arduino can now go out of sync at start-up. To get around this, the A3 (ROM Half) pin
    has now been tied to GND via a 10K pull-down resistor, so at power-up it defaults to LOW (SNA-ROM).
  
### PCB Design (Ver 2.40 Schematic)
<img src="Documents/Schematic/Schematic-v2.40_ZX-Spectrum-48k-Arduino-Interface-Game-Loader_2026-06-20.png" alt="Circuit Diagram" width="55%" >

    The 74HC574 latch replaces the previous 1‑bit pulse‑halt protocol, which was ok for keyboard input but too slow for large 
    data transfers such as screenshots.
    
### Hardware Design (Ver 0.21 - prototype)
I've been using JLCPCB with EasyEDA for my PCB design and fabrication, as EasyEDA is a free and simple-to-use circuit designer

<img src="/Documents/Pictures0.21/PCB_Unpopulated_v0.21.png" alt="Front" width="23%">
<img src="/Documents/Pictures0.21/PCB_Back_v0.21.png" alt="Back" width="28%" >
<img src="/Documents/Pictures0.21/PCB_Front_v0.21.png" alt="Photo view" width="26%" >

### PCB Design (Ver 0.21)
<img align="right" src="Documents/Schematic/Schematic-v0.21_ZX-Spectrum-48k-Arduino-Interface-Game-Loader_2025-07-27.png" alt="Circuit Diagram" width="50%" height="50%">

The hardware design uses a minimal chip count. It includes a 27C256 EPROM, which holds the Z80 machine code for accepting data and restoring the snapshot state. The Arduino manages data transfer to the ZX Spectrum, coordinating the interface. The interface primarily utilizes the data bus, with glue logic enabling the external ROM’s function.

<i>To address issues caused by returning to the original internal ROM after loading and starting a game, the setup uses a duplicated Spectrum ROM. The external EPROM is split into two halves: the first contains the browser and game‑loading code; once a game is loaded, the second half provides the stock Spectrum ROM.</i>

- 74HC165D – The Arduino Nano has limited I/O pins, so a shift register is used to handle joystick inputs.
  - Two fire buttons are supported if using a Mega Drive controller (fire2 mapped to Up).
  - The PCB menu select button is also mapped into the same shift register, leaving one bit free for future use.
  - The Arduino masks out the menu button from the joystick data during gameplay.
- 74HC245D – Used as a transceiver (IC is unidirectional, but I've tied DIR to +5 V)
  - Enables high-impedance (Z) state (detaches Arduino from the data bus)
- 74HC32 – Provides the necessary glue logic to manage and monitor I/O signals.
- EPROM 27C256 – Stores all the Z80 code, including the browser and game launch routines.

https://oshwlab.com/titmouse001/zx-spectrum-interface (<i>link to older Ver 0.14</i>)


[TAG: Older Software Support for Legacy Circuit Designs (v0.xx)](https://github.com/titmouse001/ZX-Spectrum-48k-Arduino-Interface/releases/tag/TAG-8BitPulseVersionFor0.xxPCBs)
You can skip the ROM assembly; pre-compiled bins are here: [Ver0.24-27C256.bin](https://github.com/titmouse001/ZX-Spectrum-48k-Arduino-Interface/tree/main/Z80-Firmware/output/Ver0.24)

### Initial Prototypes...
 
#### Early Breadboard Prototype
<div style="float:left;margin:0 10px 10px 0" markdown="1">
<img src="/Documents/Initial Prototype.jpg" width="32%" height="32%">
<img src="/Documents/Initial Prototype close-up.jpg" width="32%" height="32%">
<img src="/Documents/Initial Prototype output example.jpg" width="32%" height="32%">
<div>

#### Prototype Evolving...
<img src="/Documents/Prototype Evolving zoomed.jpg" width="32%" height="32%">
<img src="/Documents/Prototype Evolving.jpg" width="32%" height="32%">
<img src="/Documents/Prototype Evolving with output view.jpg" width="32%" height="32%">

#### Next Step - The ROM
<img src="/Documents/Next step - The ROM.jpg" width="60%" height="60%">

#### Warning: No EPROMs were harmed in the making of this project… but they were definitely burned a few times!
<div style="float:left;margin:0 10px 10px 0" markdown="1">
<img src="/Documents/Setup with ROM prototype.jpg" width="32%" height="32%">
<img src="/Documents/No EPROMs Were Harmed.jpg" width="32%" height="32%">
<img src="/Documents/Burned, Not Harmed.jpg" width="32%" height="32%">
<div>
  
#### Making Progress ROM On Stripboard
<div style="float:left;margin:0 10px 10px 0" markdown="1">
<img src="/Documents/Making Progress ROM on Stripboard.jpg" width="48%" height="48%">
<img src="/Documents/Stripboard Prototype in two sections.jpg" width="48%" height="48%">
<div>

### Ver 0.01 First PCB - Mistakes Were Made!
<img src="/Documents/First PCB - mistakes were made - Back View.jpg" width="48%" height="48%">
<img src="/Documents/First PCB - mistakes were made - Front View.jpg" width="48%" height="48%">

### Ver 0.14 - Older Flat PCB

This version had extra navigation buttons on the PCB, until I worked out a way to read the Spectrum keyboard using a cunning HALT-pulse fudging protocol I came up with!

<img src="/Documents/Pictures0.14/Back3DView-ZX-Spectrum-Interface_2024-09-05.png" alt="Back" width="18%" >
<img src="/Documents/Pictures0.14/ZX-Spectrum-Interface_2024-09-05.png" alt="Photo view" width="20%" >
<img src="/Documents/Pictures0.14/Font3DView-ZX-Spectrum-Interface_2024-09-05.png" alt="Front" width="25%">

<div style="float:left;margin:0 10px 10px 0" markdown="1">
<img src="/Documents/Pictures0.14/setupview3_Version0_14.jpg" width="32%" height="32%">
<img src="/Documents/Pictures0.14/UnitView2_Version0_14.jpg" width="28%" height="29%">
<img src="/Documents/Pictures0.14/setupView2_Version0_14.jpg" width="33%" height="33%">
<div>
