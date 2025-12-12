"""
Simplified/extended MAX32664 MSBL flasher front-end.

- Uses MsblFile (msbl.py) to parse the .msbl file
- Uses bootloader_api (api.py) to talk to the SAMD21/host over Serial
- Implements a reusable run_flash(msbl_path, port) for GUI or CLI callers
- When run as a script, can optionally prompt for:
    - MSBL file (file dialog)
    - COM port (interactive selection)
"""

import sys
import time
import argparse

import colorama
from colorama import Fore

from msbl import MsblFile
from api import bootloader_api

# For optional interactive port/file selection when called from CLI
from serial.tools import list_ports
import tkinter as tk
from tkinter import filedialog


def _bytes_to_hex_str(bseq):
    """Convert a sequence of bytes/ints to an uppercase hex string with no spaces."""
    return "".join(f"{int(b):02X}" for b in bseq)


def run_flash(msbl_path: str, port: str):
    """
    Backend entry point: flash the given MSBL file to the MAX32664
    via the given serial port, using the bootloader_api.

    This is what flash_gui.py should call.
    """

    colorama.init(convert=True)

    # ----------------------------------------------------------------
    # Load MSBL file
    # ----------------------------------------------------------------
    print("Reading msbl file " + Fore.YELLOW + msbl_path + Fore.WHITE + "...", end="")
    from msbl import MsblFile
    MsblFile.pages = []
    msbl = MsblFile(msbl_path)
    print(Fore.GREEN + "Success!" + Fore.WHITE)

    msbl.print_info()

    # ----------------------------------------------------------------
    # Connect to host (SAMD21/QtPy running the flasher sketch)
    # ----------------------------------------------------------------
    print(f"Connecting to MAX32630FTHR on {Fore.YELLOW}{port}{Fore.WHITE}...", end="")
    bl = bootloader_api(port)
    print(f"{Fore.GREEN}Success!{Fore.WHITE}")

    # ----------------------------------------------------------------
    # Reset to application mode & try to read current version
    # ----------------------------------------------------------------
    print("Resetting to application mode...")
    # We don't care if this fails (maybe nothing flashed yet)
    bl.send_cmd("exit", suppress=True)

    print("Sleeping for 3s to let Sensor Hub initialize...", end="")
    time.sleep(3.0)
    print("...Done!")

    print("\tAttempting to retrieve version number...", end="")
    try:
        version = bl.send_cmd("sh_version")
        print(f"{Fore.GREEN}Success!{Fore.WHITE}")
        print(f"\tCurrent firmware is v{version}")
    except Exception as e:
        # Show the detailed error (e.g. ERR_UNAVAIL_CMD)
        print(f"{Fore.RED}Failed.{Fore.WHITE}")
        print(f"\t{e}")
        print("Failed to retrieve current version #, but there may not be anything flashed.  Attempting to proceed anyways...")

    # ----------------------------------------------------------------
    # Enter bootloader mode
    # ----------------------------------------------------------------
    print("Entering bootloader mode...", end="")
    bl.send_cmd("bootldr")
    print(f"{Fore.GREEN}Success!{Fore.WHITE}")

    # Verify operating mode is Bootloader (optional)
    print("Getting operating mode...", end="")
    op_mode = bl.send_cmd("op_mode")
    print(f"{Fore.GREEN}Success!{Fore.WHITE}")
    if op_mode != "Bootloader":
        raise Exception(f"Failed to verify bootloader mode...  Device is in {op_mode} mode.")

    # ----------------------------------------------------------------
    # Read bootloader version
    # ----------------------------------------------------------------
    print("Getting bootloader version...", end="")
    bl_version = bl.send_cmd("bootloader_version")
    print(f"{Fore.GREEN}Success!{Fore.WHITE}")
    print(f"\tBootloader version: {Fore.YELLOW}{bl_version}{Fore.WHITE}")

    # ----------------------------------------------------------------
    # Read and validate page size
    # ----------------------------------------------------------------
    print("Getting page size...", end="")
    page_size_str = bl.send_cmd("page_size")
    print(f"{Fore.GREEN}Success!{Fore.WHITE}")

    try:
        page_size = int(page_size_str)
    except ValueError:
        raise Exception(f"Failed to parse page size from bootloader: '{page_size_str}'")

    if page_size != msbl.header.pageSize:
        print(
            f"{Fore.RED}Page size in bootloader does not match page size of msbl file.  "
            f"Msbl file specifies a page size of {msbl.header.pageSize} "
            f"but bootloader has a page size of {page_size}{Fore.WHITE}"
        )
    else:
        print(
            f"Page size in bootloader matches page size of msbl file."
        )

    # ----------------------------------------------------------------
    # Set # of pages, IV, and Auth bytes
    # ----------------------------------------------------------------
    num_pages = msbl.header.numPages
    print(
        f"Setting number of pages to flash from msbl file ({num_pages})...",
        end=""
    )
    bl.send_cmd(f"num_pages {num_pages}")
    print(f"{Fore.GREEN}Success!{Fore.WHITE}")

    # IV (nonce) – 11 bytes
    iv_hex = _bytes_to_hex_str(msbl.header.nonce)
    print("Setting Initialization Vector (IV) bytes...", end="")
    bl.send_cmd(f"set_iv {iv_hex}")
    print(f"{Fore.GREEN}Success!{Fore.WHITE}")

    # Auth – 16 bytes
    auth_hex = _bytes_to_hex_str(msbl.header.auth)
    print("Setting Authentication bytes...", end="")
    bl.send_cmd(f"set_auth {auth_hex}")
    print(f"{Fore.GREEN}Success!{Fore.WHITE}")

    # ----------------------------------------------------------------
    # Erase existing firmware
    # ----------------------------------------------------------------
    print("Erasing existing msbl file...", end="")
    bl.send_cmd("erase")
    print(f"{Fore.GREEN}Success!{Fore.WHITE}")

    # ----------------------------------------------------------------
    # Flash pages
    # ----------------------------------------------------------------
    print("Flashing msbl file...")
    for i, page in enumerate(msbl.pages):
        print(f"\tFlashing page {i + 1}/{num_pages}...", end="")
        bl.flash_page(page)
        print(f"{Fore.GREEN}Success!{Fore.WHITE}")

    print("Successfully flashed all pages from msbl file.")

    # ----------------------------------------------------------------
    # Exit bootloader & verify application mode + new version
    # ----------------------------------------------------------------
    print("Resetting to application mode...")
    bl.send_cmd("exit", suppress=True)

    print("Sleeping for 3s to let Sensor Hub initialize...", end="")
    time.sleep(3.0)
    print("...Done!")

    # Verify application mode
    print(f"Retrieving operating mode...", end="")
    op_mode = bl.send_cmd("op_mode")
    print(f"{Fore.GREEN}Success!{Fore.WHITE}")

    if op_mode != "Application":
        raise Exception(f"Failed to verify bootloader mode...  Device is in {op_mode} mode.")

    # Verify new firmware version
    print("Retrieving new firmware version...", end="")
    version = bl.send_cmd("sh_version")
    print(f"{Fore.GREEN}Success!{Fore.WHITE}")
    print(f"New firmware version is {Fore.YELLOW}v{version}{Fore.WHITE}")


def _cli_select_msbl():
    """If -f not provided, open a file dialog to choose the MSBL file."""
    root = tk.Tk()
    root.withdraw()
    filename = filedialog.askopenfilename(
        title="Select MSBL file",
        filetypes=[("MSBL files", "*.msbl"), ("All files", "*.*")]
    )
    root.destroy()
    if not filename:
        print("No MSBL file selected, exiting.")
        sys.exit(1)
    return filename


def _cli_select_port():
    """If -p not provided, list COM ports and let the user choose one."""
    ports = list(list_ports.comports())
    if not ports:
        print("No COM ports found. Is the flasher board connected?")
        sys.exit(1)

    print("Available serial ports:")
    for idx, p in enumerate(ports):
        print(f"  [{idx}] {p.device} - {p.description}")

    selected = None
    while selected is None:
        choice = input("Select port index (e.g. 0): ").strip()
        if not choice.isdigit():
            print("Please enter a valid number.")
            continue
        idx = int(choice)
        if 0 <= idx < len(ports):
            selected = ports[idx].device
        else:
            print("Index out of range.")

    return selected


if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        description="MAX32664 MSBL flasher front-end"
    )
    parser.add_argument(
        "-f", "--msblfile",
        type=str,
        required=False,
        help="MSBL file to flash (if omitted, a file dialog will open)"
    )
    parser.add_argument(
        "-p", "--port",
        type=str,
        required=False,
        help="Serial port (if omitted, you will be prompted to choose)"
    )
    args = parser.parse_args()

    # Lazy-import these here so they are only required when running as a script
    from serial.tools import list_ports  # noqa: F401

    if not args.msblfile:
        args.msblfile = _cli_select_msbl()

    if not args.port:
        args.port = _cli_select_port()

    run_flash(args.msblfile, args.port)
