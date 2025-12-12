import threading
import tkinter as tk
from tkinter import ttk, scrolledtext, filedialog, messagebox
import serial.tools.list_ports
from flash import run_flash
import re

# ANSI escape sequence regex (for colorama-style coloring)
ANSI_REGEX = re.compile(r"\x1b\[(\d+)m")

# Mapping ANSI codes → (tag_name, foreground_color)
ANSI_COLORS = {
    "30": ("ansi_black",   "#000000"),
    "31": ("ansi_red",     "#CC0000"),
    "32": ("ansi_green",   "#008800"),
    "33": ("ansi_yellow",  "#AA8800"),
    "34": ("ansi_blue",    "#0044AA"),
    "35": ("ansi_magenta", "#AA00AA"),
    "36": ("ansi_cyan",    "#008888"),
    "37": ("ansi_white",   "#FFFFFF"),
    "0":  ("ansi_reset",   None),        # reset → default text color
}


class FlashGUI:
    def __init__(self, root):
        self.root = root
        root.title("MAX32664 MSBL Flasher – RIXA Engineering")
        self.flashing = False

        # ---------------- Header ----------------
        title_frame = ttk.Frame(root)
        title_frame.pack(pady=10)

        ttk.Label(
            title_frame, text="MAX32664 MSBL Flasher",
            font=("Segoe UI", 16, "bold")
        ).pack()

        ttk.Label(
            title_frame, text="RIXA Engineering 2025",
            font=("Segoe UI", 9), foreground="#666"
        ).pack()

        # ---------------- File Selection ----------------
        file_frame = ttk.Frame(root)
        file_frame.pack(fill="x", padx=10, pady=5)

        ttk.Label(file_frame, text="MSBL File:").pack(side="left")
        self.file_entry = ttk.Entry(file_frame, width=50)
        self.file_entry.pack(side="left", padx=5)
        ttk.Button(file_frame, text="Browse", command=self.browse_file).pack(side="left")

        # ---------------- Port Selection ----------------
        port_frame = ttk.Frame(root)
        port_frame.pack(fill="x", padx=10, pady=5)

        ttk.Label(port_frame, text="Serial Port:").pack(side="left")
        self.port_combo = ttk.Combobox(port_frame, values=self.get_ports(), width=20)
        self.port_combo.pack(side="left", padx=5)
        ttk.Button(port_frame, text="Refresh", command=self.refresh_ports).pack(side="left")

        # ---------------- Buttons (Flash / Reset) ----------------
        btn_frame = ttk.Frame(root)
        btn_frame.pack(pady=10)

        self.flash_button = ttk.Button(btn_frame, text="Flash Firmware", command=self.start_flash)
        self.flash_button.pack(side="left", padx=5)

        self.reset_button = ttk.Button(btn_frame, text="Reset", command=self.reset_gui)
        self.reset_button.pack(side="left", padx=5)

        # ---------------- Log Output ----------------
        log_frame = ttk.LabelFrame(root, text="Flasher Output")
        log_frame.pack(fill="both", expand=True, padx=10, pady=5)

        self.log = scrolledtext.ScrolledText(
            log_frame,
            wrap="word",
            height=18,
            font=("Consolas", 10)
        )
        self.log.pack(fill="both", expand=True)

        # Configure text tags for colors
        for code, (tag, color) in ANSI_COLORS.items():
            if color:
                self.log.tag_config(tag, foreground=color)

        # ---------------- Footer ----------------
        ttk.Label(
            root, text="RIXA Engineering 2025",
            font=("Segoe UI", 8), foreground="#888"
        ).pack(pady=6)

    # ------------------------------------------------------------------
    # Utility methods
    # ------------------------------------------------------------------

    def browse_file(self):
        fname = filedialog.askopenfilename(
            title="Select MSBL File",
            filetypes=[("MSBL files", "*.msbl"), ("All files", "*.*")]
        )
        if fname:
            self.file_entry.delete(0, tk.END)
            self.file_entry.insert(0, fname)

    def get_ports(self):
        return [p.device for p in serial.tools.list_ports.comports()]

    def refresh_ports(self):
        self.port_combo["values"] = self.get_ports()

    def reset_gui(self):
        """Clear log, refresh ports, and re-enable buttons so next unit can be programmed."""
        if self.flashing:
            messagebox.showwarning("Busy", "A flash operation is currently in progress.")
            return

        # Clear the log
        self.log.configure(state="normal")
        self.log.delete("1.0", tk.END)
        self.log.configure(state="disabled")

        # Refresh COM ports
        self.refresh_ports()

        # Re-enable Flash button
        self.flash_button.config(state="normal")

    # ------------------------------------------------------------------
    # Logging with ANSI color support
    # ------------------------------------------------------------------

    def log_write(self, text):
        """
        Insert text with ANSI color support into the Tk text widget.
        This respects embedded '\n' and 'end=""' behavior from print().
        """
        self.log.configure(state="normal")

        pos = 0
        current_tag = None

        for match in ANSI_REGEX.finditer(text):
            start, end = match.span()
            code = match.group(1)

            # Text before the ANSI code
            if start > pos:
                self.log.insert(tk.END, text[pos:start], current_tag)

            # Update current tag based on ANSI code
            tag, color = ANSI_COLORS.get(code, ("ansi_reset", None))
            current_tag = None if tag == "ansi_reset" else tag
            pos = end

        # Remaining text after last ANSI code
        if pos < len(text):
            self.log.insert(tk.END, text[pos:], current_tag)

        self.log.see(tk.END)
        self.log.configure(state="disabled")

    # ------------------------------------------------------------------
    # Flashing logic
    # ------------------------------------------------------------------

    def start_flash(self):
        msbl = self.file_entry.get().strip()
        port = self.port_combo.get().strip()

        if not msbl:
            messagebox.showerror("Error", "Please select an MSBL file.")
            return
        if not port:
            messagebox.showerror("Error", "Please select a COM port.")
            return

        if self.flashing:
            messagebox.showwarning("Busy", "Flash operation already in progress.")
            return

        self.flashing = True
        self.flash_button.config(state="disabled")
        self.log_write("Starting flash...\n")

        thread = threading.Thread(target=self.flash_worker, args=(msbl, port))
        thread.daemon = True
        thread.start()

    def flash_worker(self, msbl, port):
        try:
            import builtins
            old_print = builtins.print

            def gui_print(*args, **kwargs):
                msg = " ".join(str(a) for a in args)
                end = kwargs.get("end", "\n")  # preserve caller's end=""
                self.root.after(0, self.log_write, msg + end)

            builtins.print = gui_print

            # Run flashing logic from flash.py
            run_flash(msbl, port)

        except Exception as e:
            self.root.after(0, self.log_write, f"\nERROR: {e}\n")
            messagebox.showerror("Flash Error", str(e))

        finally:
            builtins.print = old_print
            self.flashing = False
            self.flash_button.config(state="normal")
            self.root.after(0, self.log_write, "\nFlash routine finished.\n")


# ----------------------------------------------------------------------
# Main entry point
# ----------------------------------------------------------------------
if __name__ == "__main__":
    root = tk.Tk()
    gui = FlashGUI(root)
    root.geometry("700x700")
    root.mainloop()
