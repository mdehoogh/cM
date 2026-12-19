import signal
import os
import subprocess
from ipykernel.kernelbase import Kernel
# support for svg to png conversion
import base64, tempfile, shutil
from datetime import datetime

def timestamp():
	return time.strftime("%Y%m%d-%H%M%S")

class MKernel(Kernel):
    implementation = "M"
    implementation_version = "0.2.10"
    language = "M"
    language_version = "0.2.10"
    language_info = {
        "name": "M",
        "mimetype": "text/x-m",
        "file_extension": ".m",
    }
    banner = "M Interactive Language Kernel"

    def _svg_to_png_base64(self, svg_text):
        if 'xmlns="http://w3.org"' in svg_text:
            svg_text = svg_text.replace('xmlns="http://w3.org"', 'xmlns="http://www.w3.org' + '/2000/svg"')

        try:
            import cairosvg
            png_bytes = cairosvg.svg2png(bytestring=svg_text.encode("utf-8"), scale=2.0)
            return base64.b64encode(png_bytes).decode("ascii")
        except Exception:
            pass

        # Fallback op macOS: ingebouwde QuickLook thumbnail generator (qlmanage)
        if shutil.which("qlmanage"):
            try:
                with tempfile.TemporaryDirectory() as tmpdir:
                    svg_path = os.path.join(tmpdir, "plot.svg")
                    with open(svg_path, "w", encoding="utf-8") as f:
                        f.write(svg_text)
                    subprocess.run(
                        ["qlmanage", "-t", "-s", "1280", "-o", tmpdir, svg_path],
                        stdout=subprocess.DEVNULL,
                        stderr=subprocess.DEVNULL,
                        check=True,
                    )
                    png_path = os.path.join(tmpdir, "plot.svg.png")
                    if os.path.exists(png_path):
                        with open(png_path, "rb") as f:
                            return base64.b64encode(f.read()).decode("ascii")
            except Exception:
                pass
        return None

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        signal.signal(signal.SIGINT, self._forward_sigint)
        default_m = os.path.join(os.path.dirname(os.path.abspath(__file__)), "M")
        m_bin = os.environ.get("M_EXECUTABLE", default_m)
        # replacing: m_bin = os.environ.get("M_EXECUTABLE", "/Users/marcdehoogh/cM/M")
        self.proc = subprocess.Popen(
            [m_bin, "-J"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            bufsize=0,
        )
        self._read_until_nul()

    def _forward_sigint(self, signum, frame):
        if self.proc and self.proc.poll() is None:
            self.proc.send_signal(signal.SIGINT)

    def do_interrupt(self):
        if self.proc and self.proc.poll() is None:
            self.proc.send_signal(signal.SIGINT)
        return {"status": "ok"}

    def _read_until_nul(self):
        chunks = []
        while True:
            b = self.proc.stdout.read(1)
            if not b or b == b"\x00":
                break
            chunks.append(b)
        return b"".join(chunks).decode("utf-8", errors="replace")

    def do_inspect(self, code, cursor_pos, detail_level=0, omit_sections=()):
        prefix_code = code[:cursor_pos]
        payload = ("\x03" + prefix_code + "\x00").encode("utf-8")
        self.proc.stdin.write(payload)
        self.proc.stdin.flush()

        raw = self._read_until_nul()
        lines = [line.strip() for line in raw.splitlines() if line.strip()]
        inspect_line = next((l for l in lines if l.startswith("INSPECT\t")), None)

        if not inspect_line:
            return {"status": "ok", "found": False, "data": {}, "metadata": {}}

        signature = inspect_line.split("\t", 1)[1]
        return {
            "status": "ok",
            "found": True,
            "data": {"text/plain": signature},
            "metadata": {},
        }

    def do_complete(self, code, cursor_pos):
        prefix_code = code[:cursor_pos]
        payload = ("\x02" + prefix_code + "\x00").encode("utf-8")
        self.proc.stdin.write(payload)
        self.proc.stdin.flush()

        raw = self._read_until_nul()
        lines = [line.strip() for line in raw.splitlines() if line.strip()]

        header_idx = next(
            (i for i, l in enumerate(lines) if (l.startswith("1\t") or l.startswith("2\t"))),
            -1,
        )
        if header_idx == -1 or header_idx + 1 >= len(lines):
            return {
                "status": "ok",
                "matches": [],
                "cursor_start": cursor_pos,
                "cursor_end": cursor_pos,
                "metadata": {},
            }

        _, tok_len_str = lines[header_idx].split("\t", 1)
        tok_len = int(tok_len_str)
        matches = lines[header_idx + 1:]

        return {
            "status": "ok",
            "matches": matches,
            "cursor_start": cursor_pos - tok_len,
            "cursor_end": cursor_pos,
            "metadata": {},
        }

    def do_shutdown(self, restart):
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
        return {"restart": restart}

    def do_execute(self, code, silent, store_history=True, user_expressions=None, allow_stdin=False):
        if not code.strip():
            return {"status": "ok", "execution_count": self.execution_count, "payload": [], "user_expressions": {}}

        payload = ("\x01" + code.rstrip() + "\n\x00").encode("utf-8")
        self.proc.stdin.write(payload)
        self.proc.stdin.flush()

        prev_handler = signal.signal(signal.SIGINT, self._forward_sigint)
        try:
            output = self._read_until_nul()
        finally:
            signal.signal(signal.SIGINT, prev_handler)

        if not silent and output:
            html_blocks = []
            plain_parts = []
            rest = output

            while "\x04HTML_START" in rest and "\x04HTML_END" in rest:
                before, _, after_start = rest.partition("\x04HTML_START")
                html_chunk, _, rest = after_start.partition("\x04HTML_END")
                plain_parts.append(before)
                html_blocks.append(html_chunk.strip())

            plain_parts.append(rest)
            plain_text = "".join(plain_parts)

            if plain_text.strip():
                self.send_response(
                    self.iopub_socket,
                    "stream",
                    {"name": "stdout", "text": plain_text},
                )
            for html in html_blocks:
                if "<svg " in html and "data:image/svg+xml;base64," in html:
                    svg_start = html.find("<svg ")
                    svg_end = html.find("</svg>")
                    if svg_start != -1 and svg_end != -1:
                        svg_only = html[svg_start:svg_end + 6]
                        png_b64 = self._svg_to_png_base64(svg_only)
                        if png_b64:
                            # Leid de prefix af uit de SVG-downloadnaam (bijv. "sinus-20261218-223000.svg" -> "sinus-")
                            prefix = "plot-"
                            dl_marker = 'download="'
                            dl_idx = html.find(dl_marker, svg_end)
                            if dl_idx != -1:
                                dl_end = html.find('"', dl_idx + len(dl_marker))
                                if dl_end != -1:
                                    svg_name = html[dl_idx + len(dl_marker):dl_end]
                                    base_name = svg_name[:-4] if svg_name.lower().endswith(".svg") else svg_name
                                    # Strip de 15-karakter timestamp (%Y%m%d-%H%M%S) als die erachter staat
                                    if len(base_name) > 15 and base_name[-7] == "-":
                                        prefix = base_name[:-15]
                                    else:
                                        prefix = base_name

                            png_filename = f"{prefix}{datetime.now().strftime('%Y%m%d-%H%M%S')}.png"
                            close_a = html.find("</a>", svg_end)
                            if close_a != -1:
                                png_btn = (
                                    f' <a download="{png_filename}" href="data:image/png;base64,{png_b64}" '
                                    'style="display:inline-block;margin-left:4px;font-size:11px;padding:3px 10px;'
                                    'border:1px solid #d1d5db;border-radius:4px;background:#f9fafb;'
                                    'color:#374151;text-decoration:none;">Opslaan als PNG</a>'
                                )
                                html = html[:close_a + 4] + png_btn + html[close_a + 4:]
                self.send_response(
                    self.iopub_socket,
                    "display_data",
                    {
                        "data": {
                            "text/html": html,
                            "text/plain": plain_text.strip() or "<table>",
                          },
                          "metadata": {},
                    },
                )
            """
            for html in html_blocks:
                if "<svg " in html and "data:image/svg+xml;base64," in html:
                    svg_start = html.find("<svg ")
                    svg_end = html.find("</svg>")
                    if svg_start != -1 and svg_end != -1:
                        svg_only = html[svg_start:svg_end + 6]
                        png_b64 = self._svg_to_png_base64(svg_only)
                        if png_b64:
                            png_filename = f"plot-{datetime.now().strftime('%Y%m%d-%H%M%S')}.png"
                            close_a = html.find("</a>", svg_end)
                            if close_a != -1:
                                png_btn = (
                                    f' <a download="{png_filename}" href="data:image/png;base64,{png_b64}" '
                                    'style="display:inline-block;margin-left:4px;font-size:11px;padding:3px 10px;'
                                    'border:1px solid #d1d5db;border-radius:4px;background:#f9fafb;'
                                    'color:#374151;text-decoration:none;">Opslaan als PNG</a>'
                                )
                                html = html[:close_a + 4] + png_btn + html[close_a + 4:]
                """

        return {
            "status": "ok",
            "execution_count": self.execution_count,
            "payload": [],
            "user_expressions": {},
        }


if __name__ == "__main__":
    from ipykernel.kernelapp import IPKernelApp
    IPKernelApp.launch_instance(kernel_class=MKernel)
