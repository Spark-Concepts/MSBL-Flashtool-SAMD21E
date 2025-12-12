# RIXA Engineering – MAX32664C Flashing Toolkit (2025)

This package contains everything needed to flash firmware (.msbl) to the
MAX32664C Sensor Hub using a SAMD21E-based host controller. It includes
the FlashGUI Windows tool, the SAMD21E firmware, the original Maxim
flasher source, and the default firmware file.

The process must be done in order. The SAMD21E must be flashed first.
FlashGUI will not work unless the SAMD21E firmware is already loaded.

---------------------------------------------------------------------

## 1. Flash the SAMD21E First (Required)

The SAMD21E acts as the host programmer for the MAX32664C. It performs:

- Reset and MFIO timing
- Bootloader entry and exit
- AES-192 decrypt operations
- Streaming 8 KB flash pages without STOP conditions on I2C
- Page authentication and status reporting
- Communication with FlashGUI over USB serial

If the SAMD21E is not programmed, FlashGUI cannot flash the sensor hub.

You have a couple ways to flash the SAMD21E:
  1. Flash Using Arduino IDE (recommended)
    - Install "Arduino SAMD Boards"
    - Open the file:  `SAMD21E_MSBL-Flasher_V0.ino`
    - Select board: "SAMD21E DevBoard"
    - Select the COM port
    - Click Upload
  2. Flash Using BIN Files
    - You may use [bossac](https://github.com/shumatech/BOSSA/releases), Arduino CLI, PlatformIO, or Microchip Studio.
      Example:
        Flash BIN using BOSSA: `bossac -e -w -v -b -R SAMD21E_MSBL-Flasher.bin -p <PORT_NAME>`

---------------------------------------------------------------------

## 2. Flash the MAX32664C Using FlashGUI or Original MAX Flashtool

Once the SAMD21E is programmed (see above), you may flash the sensor hub.

FlashGUI provides:

- COM port selector
- File browser to select .msbl
- Color-coded terminal output (optional)
- Reset COM port and clear screen button
- Automatic page handling, IV/authentication, and verification

### Steps

  1. Open FlashGUI.exe
  2. Select the COM port corresponding to the SAMD21E
  3. Select the .msbl file  
     (default included: `MAX32664C_MAX86174_WHRM_AEC_SCD_WSPO2_C_35.7.1.msbl`)
  4. Click "Flash Firmware"
  5. Wait for the tool to:
     - Reset to application mode
     - Retrieve current firmware version
     - Enter bootloader mode
     - Verify bootloader version
     - Set page size and page count
     - Send IV and authentication bytes
     - Erase old firmware
     - Flash all pages
     - Reset to application mode
     - Read and display new version

If flashing fails, use the "Reset" button in FlashGUI to clear the COM port,
reset internal counters, and clear the terminal window.

---------------------------------------------------------------------

## 3. Using the Original Maxim Flashtool

The package includes the original MAX32630FTHR-based flashtool from
Maxim/Analog Devices. It is compatible with the included .msbl file.
This tool can be used for verification or testing.

Our SAMD21E implementation is based on the same firmware and bootloader
protocol used by the official tool.

---------------------------------------------------------------------

## 4. Included Files

```
/FlashGUI_SourceCode
    FlashGUI.exe 
    flash_gui.py
    flash.py
    api.py
    msbl.py
    requirments.txt

/SAMD21E Firmware
    SAMD21E_MSBL-Flasher_V0.ino
    samd21e_msbl_flasher.bin

/Maxim_Original
    Original MAX32630FTHR flasher source

/msbl
    MAX32664C_MAX86174_WHRM_AEC_SCD_WSPO2_C_35.7.1.msbl
```

---------------------------------------------------------------------

## 5. Notes

- The SAMD21E must always be flashed first.
- FlashGUI will not work with an unprogrammed board.
- The Reset button in FlashGUI clears the interface for flashing multiple units.
- The .msbl file must match the MAX32664 variant (this package is for the C variant).
- Baud rate for SAMD21E host programming: 115200.

---------------------------------------------------------------------

## 6. Support

For questions or help:
bill@rixaengineering.com

---------------------------------------------------------------------

## 7. Credits

- Based on Maxim Integrated / Analog Devices MAX32630FTHR flasher
- Modified and adapted for SAMD21E by RIXA Engineering (2025)
