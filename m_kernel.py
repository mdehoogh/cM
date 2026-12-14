import os
import subprocess
from ipykernel.kernelbase import Kernel


class MKernel(Kernel):
    implementation = "M"
    implementation_version = "0.2.10"
    language = "M"
    language_version = "0.2.10"
    language_info = {
        "name": "M",
        "mimetype": "text/plain",
        "file_extension": ".m",
    }
    banner = "M Interactive Language Kernel"

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        m_bin = os.environ.get("M_EXECUTABLE", "/Users/marcdehoogh/cM/M")
        self.proc = subprocess.Popen(
            [m_bin, "-J"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            bufsize=0,
        )
        # Drain initial startup banner up to the first NUL byte
        self._read_until_nul()

    def _read_until_nul(self):
        chunks = []
        while True:
            b = self.proc.stdout.read(1)
            if not b or b == b"\x00":
                break
            chunks.append(b)
        return b"".join(chunks).decode("utf-8", errors="replace")

    # robust version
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
    """ replacing:
    def do_complete(self, code, cursor_pos):
        prefix_code = code[:cursor_pos]
        payload = ("\x02" + prefix_code + "\x00").encode("utf-8")
        self.proc.stdin.write(payload)
        self.proc.stdin.flush()

        raw = self._read_until_nul().strip()
        lines = [line for line in raw.splitlines() if line]
        if len(lines) < 2 or "\t" not in lines[0]:
            return {
                "status": "ok",
                "matches": [],
                "cursor_start": cursor_pos,
                "cursor_end": cursor_pos,
                "metadata": {},
            }

        _, tok_len_str = lines[0].split("\t", 1)
        tok_len = int(tok_len_str)
        matches = lines[1:]

        return {
           "status": "ok",
           "matches": matches,
           "cursor_start": cursor_pos - tok_len,
           "cursor_end": cursor_pos,
           "metadata": {},
        }
    """
    def do_execute(self, code, silent, store_history=True, user_expressions=None, allow_stdin=False):
        if not code.strip():
            return {"status": "ok", "execution_count": self.execution_count, "payload": [], "user_expressions": {}}

        payload = ("\x01" + code.rstrip() + "\n\x00").encode("utf-8")
        self.proc.stdin.write(payload)
        self.proc.stdin.flush()

        output = self._read_until_nul()

        if not silent and output:
            self.send_response(
                self.iopub_socket,
                "stream",
                {"name": "stdout", "text": output},
            )

        return {
            "status": "ok",
            "execution_count": self.execution_count,
            "payload": [],
            "user_expressions": {},
        }

    def do_shutdown(self, restart):
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
        return {"restart": restart}


if __name__ == "__main__":
    from ipykernel.kernelapp import IPKernelApp
    IPKernelApp.launch_instance(kernel_class=MKernel)
