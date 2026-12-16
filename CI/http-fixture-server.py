#!/usr/bin/env python3
"""Minimal fixture HTTP server for Mudlet's busted networking specs.

Serves the sibling ``http-fixtures/`` directory over localhost so the Lua test
suite can exercise getHTTP/downloadFile against a real, local endpoint instead
of the public internet.

A GET below ``/media`` for a ``.wav`` is answered with a generated WAV rather
than from disk (GET only, as with ``/echo`` below): the media specs need a file
long enough to still be playing when they look, whether they expect that or not,
and generating silence keeps an 80KB binary out of the repository.

Requests below ``/echo`` are answered by an echo endpoint instead of from disk:
it accepts GET and every verb this handler has no method of its own for
(postHTTP/putHTTP/deleteHTTP/customHTTP all need one) and reports the method,
path, request headers and body it received back in the response body, which is
what lets a spec prove that what Mudlet put on the wire is what the caller
asked for. HEAD is the one exception: it keeps serving files from disk.

Requests below ``/redirect/`` are redirected, whatever their verb except HEAD:
``/redirect/307/echo`` answers 307 pointing at ``/echo``, and targets can nest to
make a chain. ``/redirect/loop`` redirects to itself.

Requests to ``/hangup`` get no response at all, whatever their verb except HEAD:
the connection just closes. A closed port would show the same failure, but
Windows retries the connect for seconds before giving up on one.

An OS-assigned (ephemeral) port is used rather than a fixed one: Mudlet CI may
run several jobs on the same machine, and a hard-coded port would risk
collisions there. The chosen port is written to the file named by the
``MUDLET_TEST_HTTP_PORT_FILE`` environment variable so the launching CI step can
forward it to Mudlet as ``MUDLET_TEST_HTTP_PORT``.
"""

import http.server
import os
import socketserver
import struct

FIXTURES_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "http-fixtures")

ECHO_PATH = "/echo"

MEDIA_PATH = "/media/"

BINARY_ERROR_PATH = "/binary-error"

REDIRECT_PATH = "/redirect/"

HANGUP_PATH = "/hangup"

# Long enough that a spec which starts playback still has it running when it
# asks what is playing, and that one which expects no playback would have seen
# it by then.
MEDIA_SECONDS = 10


def silent_wav(seconds):
    """A WAV of the given length: 8 bit, 8kHz mono silence, which needs no codec beyond PCM."""
    sample_rate = 8000
    # 128 is silence for unsigned 8 bit samples
    samples = b"\x80" * (sample_rate * seconds)
    # chunk size, PCM format, channels, sample rate, byte rate, block align, bits
    header = b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, sample_rate, sample_rate, 1, 8)
    data = b"data" + struct.pack("<I", len(samples)) + samples
    body = b"WAVE" + header + data
    return b"RIFF" + struct.pack("<I", len(body)) + body


class QuietHandler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=FIXTURES_DIR, **kwargs)

    def log_message(self, *args):
        # Keep CI logs quiet; the tests assert on effects, not on server chatter.
        pass

    def end_headers(self):
        # Both are sent on every response, including the static file ones, so a
        # spec can assert that the response headers and cookies tables Mudlet
        # builds reach Lua.
        self.send_header("X-Mudlet-Fixture", "1")
        self.send_header("Set-Cookie", "mudlet-fixture=1; Path=/")
        super().end_headers()

    def do_GET(self):
        if self.path == HANGUP_PATH:
            self.hang_up()
            return
        if self.redirect_requested():
            self.redirect()
            return
        if self.echo_requested():
            self.echo()
            return
        if self.media_requested():
            self.serve_media()
            return
        if self.path == BINARY_ERROR_PATH:
            self.serve_binary_error()
            return
        super().do_GET()

    def serve_binary_error(self):
        """An error body that is not text, so a spec can check error events carry it unchanged."""
        payload = b"a\x00b\xffc"
        self.send_response(500)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def media_requested(self):
        return self.path.startswith(MEDIA_PATH) and self.path.endswith(".wav")

    def serve_media(self):
        payload = silent_wav(MEDIA_SECONDS)
        self.send_response(200)
        self.send_header("Content-Type", "audio/wav")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def __getattr__(self, name):
        # BaseHTTPRequestHandler dispatches "VERB /path" to a do_VERB method and
        # answers 501 when there is none. Only GET and HEAD have one, so every
        # other verb - POST/PUT/DELETE plus whatever customHTTP() invents - is
        # routed here and handled by the echo endpoint. Matching against the
        # verb being dispatched keeps a mistyped attribute elsewhere in this
        # class an AttributeError instead of silently becoming an echo.
        # __dict__ rather than self.command: the attribute only exists once a
        # request line has been parsed, and reading it through the instance
        # would come straight back here.
        if name.startswith("do_") and name == "do_%s" % self.__dict__.get("command"):
            return self.echo
        raise AttributeError(name)

    def echo_requested(self):
        return self.path == ECHO_PATH or self.path.startswith(ECHO_PATH + "/") or self.path.startswith(ECHO_PATH + "?")

    def read_body(self):
        try:
            length = int(self.headers.get("Content-Length") or 0)
        except ValueError:
            length = 0
        return self.rfile.read(length) if length > 0 else b""

    def redirect_requested(self):
        return self.path.startswith(REDIRECT_PATH)

    def redirect(self):
        # Closing with an upload still unread would reset the connection under the client
        self.read_body()
        code, _, target = self.path[len(REDIRECT_PATH):].partition("/")
        looping = code == "loop"
        self.send_response(302 if looping else int(code))
        self.send_header("Location", self.path if looping else "/" + target)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def hang_up(self):
        self.read_body()
        self.close_connection = True

    def echo(self):
        if self.path == HANGUP_PATH:
            self.hang_up()
            return
        if self.redirect_requested():
            self.redirect()
            return
        if not self.echo_requested():
            self.send_error(404, "Not Found", "only %s answers this method" % ECHO_PATH)
            return

        body = self.read_body()

        lines = ["method=%s" % self.command, "path=%s" % self.path]
        for name, value in self.headers.items():
            lines.append("header:%s=%s" % (name.lower(), value))
        # The body as hex too, since the decoded copy cannot show bytes that are not UTF-8
        lines.append("bodyhex=%s" % body.hex())
        # Body last: it is the only part that may itself contain newlines.
        lines.append("body=%s" % body.decode("utf-8", "replace"))
        payload = "\n".join(lines).encode("utf-8")

        self.send_response(200)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)


class ThreadingServer(socketserver.ThreadingMixIn, socketserver.TCPServer):
    # A connection per thread: Qt can open a spare connection for queued requests
    # and leave it idle, and a single-threaded server waiting on that one for a
    # request line would hold up every connection queued behind it.
    daemon_threads = True


def main():
    with ThreadingServer(("127.0.0.1", 0), QuietHandler) as httpd:
        port = httpd.server_address[1]
        port_file = os.environ.get("MUDLET_TEST_HTTP_PORT_FILE")
        if port_file:
            # Write then rename so the launcher never reads a torn/empty port.
            tmp_file = port_file + ".tmp"
            with open(tmp_file, "w", encoding="utf-8") as handle:
                handle.write(str(port))
            os.replace(tmp_file, port_file)
        print(f"Serving Mudlet test fixtures on http://127.0.0.1:{port}", flush=True)
        httpd.serve_forever()


if __name__ == "__main__":
    main()
