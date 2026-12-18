"""Scriptable adversarial HTTP/2 loopback server for RetroZilla tests (Card 243).

Subclasses RZTlsServer (Card 242). When ALPN negotiates 'h2', speaks RFC 9113
HTTP/2 with real HPACK decoding, connection/stream flow control, and scriptable
adversarial scenarios selected by path prefix '/__rz/h2/<scenario>/...' or by
server default_scenario. When ALPN negotiates 'http/1.1' (or none), falls back
to RZTlsServer's HTTP/1.1 handler.

Python 3 standard library only.
"""

from __future__ import annotations

import base64
import json
import mimetypes
import os
import socket
import ssl
import struct
import threading
import urllib.parse

from .hpack import HpackDecoder, HpackError, encode_headers, encode_string
from .obslog import extract_token
from .tls_server import (
    DEFAULT_CERTFILE,
    DEFAULT_KEYFILE,
    OBS_ECHO_PATH,
    OBS_LOG_PATH,
    OBS_LOG_RESET_PATH,
    REPORT_PATH,
    RZTlsServer,
    RZTestRequestHandler,
    inject,
)

CLIENT_PREFACE = b"PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n"

FRAME_DATA = 0x0
FRAME_HEADERS = 0x1
FRAME_PRIORITY = 0x2
FRAME_RST_STREAM = 0x3
FRAME_SETTINGS = 0x4
FRAME_PUSH_PROMISE = 0x5
FRAME_PING = 0x6
FRAME_GOAWAY = 0x7
FRAME_WINDOW_UPDATE = 0x8
FRAME_CONTINUATION = 0x9

FLAG_END_STREAM = 0x1
FLAG_ACK = 0x1
FLAG_END_HEADERS = 0x4
FLAG_PADDED = 0x8
FLAG_PRIORITY = 0x20

SETTINGS_HEADER_TABLE_SIZE = 0x1
SETTINGS_ENABLE_PUSH = 0x2
SETTINGS_MAX_CONCURRENT_STREAMS = 0x3
SETTINGS_INITIAL_WINDOW_SIZE = 0x4
SETTINGS_MAX_FRAME_SIZE = 0x5
SETTINGS_MAX_HEADER_LIST_SIZE = 0x6

ERROR_CODES = {
    "NO_ERROR": 0x0,
    "PROTOCOL_ERROR": 0x1,
    "INTERNAL_ERROR": 0x2,
    "FLOW_CONTROL_ERROR": 0x3,
    "SETTINGS_TIMEOUT": 0x4,
    "STREAM_CLOSED": 0x5,
    "FRAME_SIZE_ERROR": 0x6,
    "REFUSED_STREAM": 0x7,
    "CANCEL": 0x8,
    "COMPRESSION_ERROR": 0x9,
    "CONNECT_ERROR": 0xA,
    "ENHANCE_YOUR_CALM": 0xB,
    "INADEQUATE_SECURITY": 0xC,
    "HTTP_1_1_REQUIRED": 0xD,
}

H2_SCENARIO_PREFIX = "/__rz/h2/"
DEFAULT_H2_ALPN = ("h2", "http/1.1")


def pack_frame(ftype: int, flags: int, stream_id: int, payload: bytes = b"") -> bytes:
    """Serialize a 9-byte RFC 9113 frame header + payload."""
    length = len(payload)
    hdr = struct.pack(
        "!HBBBI",
        (length >> 8) & 0xFFFF,
        length & 0xFF,
        ftype & 0xFF,
        flags & 0xFF,
        stream_id & 0x7FFFFFFF,
    )
    return hdr + payload


def pack_settings(settings_pairs, ack: bool = False) -> bytes:
    if ack:
        return pack_frame(FRAME_SETTINGS, FLAG_ACK, 0, b"")
    payload = b"".join(struct.pack("!HI", sid, val) for sid, val in settings_pairs)
    return pack_frame(FRAME_SETTINGS, 0, 0, payload)


def _encode_raw_headers(headers) -> bytes:
    """Encode (name, value) pairs as raw literal-without-indexing HPACK without lowercasing."""
    out = bytearray()
    for name, value in headers:
        out.append(0x00)
        out.extend(encode_string(name))
        out.extend(encode_string(value))
    return bytes(out)


def read_exact(sock, n: int):
    """Read exactly n bytes from sock, or return None on clean EOF."""
    buf = bytearray()
    while len(buf) < n:
        try:
            chunk = sock.recv(n - len(buf))
        except (OSError, ssl.SSLError):
            return None
        if not chunk:
            return None
        buf.extend(chunk)
    return bytes(buf)


def read_frame(sock):
    """Read one HTTP/2 frame; returns (ftype, flags, stream_id, payload) or None."""
    hdr = read_exact(sock, 9)
    if hdr is None:
        return None
    hi, lo, ftype, flags, sid = struct.unpack("!HBBBI", hdr)
    length = (hi << 8) | lo
    sid &= 0x7FFFFFFF
    payload = b""
    if length > 0:
        payload = read_exact(sock, length)
        if payload is None:
            return None
    return ftype, flags, sid, payload


def parse_scenario(spec):
    """Parse scenario spec string into (name, arg)."""
    if not spec:
        return "normal", None
    if "=" in spec:
        name, raw_arg = spec.split("=", 1)
        return name.strip().lower(), raw_arg.strip()
    return spec.strip().lower(), None


def parse_error_code(raw, default=ERROR_CODES["INTERNAL_ERROR"]):
    if raw is None:
        return default
    up = str(raw).strip().upper()
    if up in ERROR_CODES:
        return ERROR_CODES[up]
    try:
        return int(up, 0)
    except ValueError:
        return default


def extract_scenario_from_path(path: str, default_scenario=None):
    """Extract (scenario_name, scenario_arg, rest_path) from a request path."""
    parts = urllib.parse.urlsplit(path or "/")
    if parts.path.startswith(H2_SCENARIO_PREFIX):
        tail = parts.path[len(H2_SCENARIO_PREFIX):]
        seg, _, rest = tail.partition("/")
        name, arg = parse_scenario(urllib.parse.unquote(seg))
        return name, arg, "/" + rest
    name, arg = parse_scenario(default_scenario)
    return name, arg, parts.path


class _HeadersLookup:
    """Case-insensitive dict-like wrapper for extract_token()."""

    def __init__(self, pairs):
        self._map = {}
        for k, v in pairs:
            lk = k.lower()
            if lk not in self._map:
                self._map[lk] = v

    def get(self, key, default=None):
        return self._map.get(key.lower(), default)


class H2ConnectionHandler:
    """Handles a single HTTP/2 connection on an already-handshaken TLS socket."""

    def __init__(self, sock, server, conn_id, default_scenario=None, basic_auth_creds=("rzuser", "rzpass")):
        self.sock = sock
        self.server = server
        self.conn_id = conn_id
        self.default_scenario = default_scenario
        self.basic_auth_creds = basic_auth_creds
        self.decoder = HpackDecoder(max_table_size=4096)

        self.peer_max_frame_size = 16384
        self.peer_initial_window = 65535
        self.conn_send_window = 65535
        self.streams = {}
        self.pending_data = {}  # stream_id -> {"buf": bytes, "offset": int, "trailers": list|None}
        self.expecting_continuation_sid = None
        self.conn_tokens = set()
        self.closed = False

        self._conn_info = self._inspect_tls()

    def _inspect_tls(self):
        if isinstance(self.sock, ssl.SSLSocket):
            cipher = None
            try:
                ct = self.sock.cipher()
                cipher = ct[0] if ct else None
            except OSError:
                pass
            alpn = None
            try:
                alpn = self.sock.selected_alpn_protocol()
            except (AttributeError, OSError):
                pass
            version = None
            try:
                version = self.sock.version()
            except OSError:
                pass
            return {"tls": True, "tls_version": version, "alpn": alpn, "cipher": cipher}
        return {"tls": False, "tls_version": None, "alpn": "h2", "cipher": None}

    def _send(self, raw: bytes):
        if self.closed:
            return
        try:
            self.sock.sendall(raw)
        except (OSError, ssl.SSLError):
            self.closed = True

    def _record_conn(self, token: str):
        self.conn_tokens.add(token)
        self.server.obslog.record_connection(
            token,
            self.conn_id,
            tls=self._conn_info["tls"],
            tls_version=self._conn_info["tls_version"],
            alpn=self._conn_info["alpn"],
            cipher=self._conn_info["cipher"],
        )

    def _initial_settings(self):
        sname, sarg = parse_scenario(self.default_scenario)
        pairs = [(SETTINGS_MAX_CONCURRENT_STREAMS, 100)]
        if sname == "max-streams" and sarg is not None:
            try:
                pairs = [(SETTINGS_MAX_CONCURRENT_STREAMS, max(1, int(sarg)))]
            except ValueError:
                pass
        elif sname == "huge-max-frame-size":
            pairs.append((SETTINGS_MAX_FRAME_SIZE, 16777215))
        return pairs

    def run(self):
        self.sock.settimeout(15.0)
        preface = read_exact(self.sock, len(CLIENT_PREFACE))
        if preface != CLIENT_PREFACE:
            return
        self._send(pack_settings(self._initial_settings()))

        while not self.closed:
            frame = read_frame(self.sock)
            if frame is None:
                break
            ftype, flags, sid, payload = frame

            if self.expecting_continuation_sid is not None:
                if ftype != FRAME_CONTINUATION or sid != self.expecting_continuation_sid:
                    self._send_goaway(0, ERROR_CODES["PROTOCOL_ERROR"])
                    break
                self._handle_continuation(sid, flags, payload)
                continue

            if ftype == FRAME_SETTINGS:
                self._handle_settings(flags, payload)
            elif ftype == FRAME_PING:
                if not (flags & FLAG_ACK) and len(payload) == 8:
                    self._send(pack_frame(FRAME_PING, FLAG_ACK, 0, payload))
            elif ftype == FRAME_WINDOW_UPDATE:
                self._handle_window_update(sid, payload)
            elif ftype == FRAME_HEADERS:
                self._handle_headers(sid, flags, payload)
            elif ftype == FRAME_DATA:
                self._handle_data(sid, flags, payload)
            elif ftype == FRAME_RST_STREAM:
                if len(payload) == 4:
                    err_code = struct.unpack("!I", payload)[0]
                    st = self.streams.get(sid)
                    req_path = st.get("path", "") if st else ""
                    with self.server._rst_lock:
                        self.server.rst_streams.append(
                            {
                                "stream_id": sid,
                                "error_code": err_code,
                                "path": req_path,
                            }
                        )
                self.pending_data.pop(sid, None)
                self.streams.pop(sid, None)
            elif ftype == FRAME_GOAWAY:
                break
            elif ftype == FRAME_PRIORITY:
                pass

    def _send_goaway(self, last_sid: int, error_code: int):
        payload = struct.pack("!II", last_sid & 0x7FFFFFFF, error_code & 0xFFFFFFFF)
        self._send(pack_frame(FRAME_GOAWAY, 0, 0, payload))

    def _send_rst_stream(self, sid: int, error_code: int):
        self._send(pack_frame(FRAME_RST_STREAM, 0, sid, struct.pack("!I", error_code & 0xFFFFFFFF)))
        self.pending_data.pop(sid, None)

    def _handle_settings(self, flags: int, payload: bytes):
        if flags & FLAG_ACK:
            return
        pos = 0
        while pos + 6 <= len(payload):
            ident, val = struct.unpack("!HI", payload[pos:pos + 6])
            pos += 6
            if ident == SETTINGS_HEADER_TABLE_SIZE:
                self.decoder.set_max_table_size(val)
            elif ident == SETTINGS_INITIAL_WINDOW_SIZE:
                delta = val - self.peer_initial_window
                self.peer_initial_window = val
                for st in self.streams.values():
                    st["send_window"] += delta
            elif ident == SETTINGS_MAX_FRAME_SIZE and 16384 <= val <= 16777215:
                self.peer_max_frame_size = val
        self._send(pack_settings((), ack=True))
        self._flush_pending_data()

    def _handle_window_update(self, sid: int, payload: bytes):
        if len(payload) != 4:
            return
        inc = struct.unpack("!I", payload)[0] & 0x7FFFFFFF
        if inc == 0:
            return
        if sid == 0:
            self.conn_send_window += inc
        elif sid in self.streams:
            self.streams[sid]["send_window"] += inc
        for tok in list(self.conn_tokens):
            self.server.obslog.record_window_update(tok, self.conn_id, inc, stream_id=sid)
        self._flush_pending_data()

    def _strip_headers_padding_priority(self, flags: int, payload: bytes) -> bytes:
        pos = 0
        pad_len = 0
        if flags & FLAG_PADDED:
            if not payload:
                return b""
            pad_len = payload[0]
            pos += 1
        if flags & FLAG_PRIORITY:
            pos += 5
        end = len(payload) - pad_len
        return payload[pos:max(pos, end)]

    def _handle_headers(self, sid: int, flags: int, payload: bytes):
        frag = self._strip_headers_padding_priority(flags, payload)
        st = self.streams.get(sid)
        if st is None:
            st = {
                "id": sid,
                "header_buf": bytearray(),
                "headers": [],
                "body": bytearray(),
                "end_stream_on_headers": bool(flags & FLAG_END_STREAM),
                "end_stream": bool(flags & FLAG_END_STREAM),
                "send_window": self.peer_initial_window,
            }
            self.streams[sid] = st
        else:
            if flags & FLAG_END_STREAM:
                st["end_stream"] = True
        st["header_buf"].extend(frag)
        if flags & FLAG_END_HEADERS:
            self._finish_headers(st)
        else:
            self.expecting_continuation_sid = sid

    def _handle_continuation(self, sid: int, flags: int, payload: bytes):
        st = self.streams[sid]
        st["header_buf"].extend(payload)
        if flags & FLAG_END_HEADERS:
            self.expecting_continuation_sid = None
            self._finish_headers(st)

    def _finish_headers(self, st):
        try:
            decoded = self.decoder.decode(bytes(st["header_buf"]))
        except HpackError:
            self._send_goaway(st["id"], ERROR_CODES["COMPRESSION_ERROR"])
            self.closed = True
            return
        st["header_buf"].clear()
        st["headers"].extend(decoded)
        if st["end_stream"]:
            self._dispatch_request(st)

    def _handle_data(self, sid: int, flags: int, payload: bytes):
        raw = payload
        if flags & FLAG_PADDED and payload:
            pad_len = payload[0]
            raw = payload[1:max(1, len(payload) - pad_len)]
        if len(payload) > 0:
            wu = struct.pack("!I", len(payload) & 0x7FFFFFFF)
            self._send(pack_frame(FRAME_WINDOW_UPDATE, 0, 0, wu))
            self._send(pack_frame(FRAME_WINDOW_UPDATE, 0, sid, wu))
        st = self.streams.get(sid)
        if st is None:
            return
        st["body"].extend(raw)
        if flags & FLAG_END_STREAM:
            st["end_stream"] = True
            self._dispatch_request(st)

    def _send_response_headers(self, sid: int, headers, end_stream: bool = False):
        block = encode_headers(headers)
        flags = FLAG_END_HEADERS | (FLAG_END_STREAM if end_stream else 0)
        self._send(pack_frame(FRAME_HEADERS, flags, sid, block))

    def _queue_response_body(self, sid: int, body: bytes, trailers=None, bypass_window: bool = False):
        if bypass_window:
            # Used for huge-max-frame-size adversarial test (sends one oversized frame).
            flags = 0 if trailers else FLAG_END_STREAM
            self._send(pack_frame(FRAME_DATA, flags, sid, body))
            if trailers:
                self._send_response_headers(sid, trailers, end_stream=True)
            return
        self.pending_data[sid] = {"buf": body, "offset": 0, "trailers": trailers}
        self._flush_pending_data()

    def _flush_pending_data(self):
        done = []
        for sid, item in list(self.pending_data.items()):
            st = self.streams.get(sid)
            if st is None:
                done.append(sid)
                continue
            buf = item["buf"]
            off = item["offset"]
            while off < len(buf):
                avail = min(self.conn_send_window, st["send_window"], self.peer_max_frame_size)
                if avail <= 0:
                    break
                chunk = buf[off:off + avail]
                off += len(chunk)
                self.conn_send_window -= len(chunk)
                st["send_window"] -= len(chunk)
                is_last = (off >= len(buf)) and not item["trailers"]
                flags = FLAG_END_STREAM if is_last else 0
                self._send(pack_frame(FRAME_DATA, flags, sid, chunk))
            item["offset"] = off
            if off >= len(buf):
                if item["trailers"]:
                    self._send_response_headers(sid, item["trailers"], end_stream=True)
                elif len(buf) == 0:
                    self._send(pack_frame(FRAME_DATA, FLAG_END_STREAM, sid, b""))
                done.append(sid)
        for sid in done:
            self.pending_data.pop(sid, None)

    def _send_simple(self, sid: int, status: int, content_type: str, body: bytes, extra_headers=None):
        hdrs = [
            (":status", str(status)),
            ("content-type", content_type),
            ("content-length", str(len(body))),
            ("cache-control", "no-store"),
        ]
        if extra_headers:
            hdrs.extend(extra_headers)
        if not body:
            self._send_response_headers(sid, hdrs, end_stream=True)
        else:
            self._send_response_headers(sid, hdrs, end_stream=False)
            self._queue_response_body(sid, body)

    def _dispatch_request(self, st):
        sid = st["id"]
        pseudos = {}
        regular = []
        for k, v in st["headers"]:
            if k.startswith(":"):
                pseudos[k] = v
            else:
                regular.append((k, v))

        method = pseudos.get(":method", "GET")
        full_path = pseudos.get(":path", "/")
        st["path"] = full_path
        body = bytes(st["body"])
        parts = urllib.parse.urlsplit(full_path)
        hdr_lookup = _HeadersLookup(regular)
        token = extract_token(full_path, hdr_lookup)

        # Control endpoints (not logged as observed requests, matching HTTP/1.1 handler).
        if parts.path == OBS_LOG_PATH:
            payload = (json.dumps(self.server.obslog.snapshot(token), sort_keys=True) + "\n").encode("utf-8")
            self._send_simple(sid, 200, "application/json", payload)
            return
        if parts.path == OBS_LOG_RESET_PATH:
            self.server.obslog.reset(token)
            payload = (json.dumps({"ok": True, "token": token}, sort_keys=True) + "\n").encode("utf-8")
            self._send_simple(sid, 200, "application/json", payload)
            return
        if parts.path == REPORT_PATH and method == "POST":
            page = urllib.parse.parse_qs(parts.query).get("page", [""])[0]
            self.server.set_report(page, body.decode("utf-8", "replace"))
            self._send_response_headers(sid, [(":status", "204")], end_stream=True)
            return

        sname, sarg, rest_path = extract_scenario_from_path(full_path, self.default_scenario)
        self._record_conn(token)
        self.server.obslog.record_request(
            token,
            method,
            full_path,
            regular,
            body,
            extra={
                "stream_id": sid,
                "pseudo_headers": pseudos,
                "end_stream_on_headers": st["end_stream_on_headers"],
                "scenario": sname if sarg is None else "%s=%s" % (sname, sarg),
            },
        )

        # Scenario dispatch when explicitly requested via /__rz/h2/<scenario>/...
        if parts.path.startswith(H2_SCENARIO_PREFIX):
            self._run_scenario(sid, sname, sarg, method, full_path, regular, body)
            return

        if parts.path == OBS_ECHO_PATH:
            resp = json.dumps(
                {"ok": True, "method": method, "path": full_path, "body_length": len(body)},
                sort_keys=True,
            ).encode("utf-8")
            self._send_simple(sid, 200, "application/json", resp)
            return

        self._serve_static(sid, parts.path)

    def _run_scenario(self, sid, sname, sarg, method, full_path, regular, body):
        if sname == "rst-after-body":
            self._send_rst_stream(sid, parse_error_code(sarg, ERROR_CODES["INTERNAL_ERROR"]))
            return

        if sname == "goaway":
            last_sid = int(sarg) if (sarg and sarg.isdigit()) else 0
            self._send_goaway(last_sid, ERROR_CODES["NO_ERROR"])
            return

        if sname == "login":
            # Form login shape: POST answers 302 with session cookies.
            headers = [(":status", "302"), ("location", OBS_ECHO_PATH + "?kind=after-login")]
            for name in ("rz_u", "rz_k", "rz_sid"):
                headers.append(("set-cookie", name + "=1; path=/; secure; SameSite=Lax; HttpOnly"))
            headers.append(("content-length", "0"))
            self._send_response_headers(sid, headers, end_stream=True)
            return

        if sname == "drop-socket-mid-response":
            self._send_response_headers(
                sid,
                [(":status", "200"), ("content-type", "text/plain"), ("content-length", "4096")],
                end_stream=False,
            )
            self._send(pack_frame(FRAME_DATA, 0, sid, b"partial-body-before-drop"))
            self.closed = True
            try:
                self.sock.close()
            except OSError:
                pass
            return

        if sname == "large-headers-body":
            size = int(sarg) if (sarg and sarg.isdigit()) else 6000
            extra = [("x-pad-" + str(i), "p" * 230) for i in range(10)]
            body_bytes = b"A" * size
            self._send_simple(sid, 200, "text/plain", body_bytes, extra_headers=extra)
            return

        if sname == "trailers":
            self._send_response_headers(
                sid,
                [(":status", "200"), ("content-type", "text/plain"), ("cache-control", "no-store")],
                end_stream=False,
            )
            self._queue_response_body(
                sid,
                b"trailers-body-ok",
                trailers=[("x-rz-trailer", "trailer-ok")],
            )
            return

        if sname == "no-status":
            self._send_response_headers(
                sid,
                [("content-type", "text/plain"), ("x-rz-missing-status", "1")],
                end_stream=True,
            )
            return

        if sname == "continuation-flood":
            count = int(sarg) if (sarg and sarg.isdigit()) else 32
            first_block = encode_headers([(":status", "200"), ("content-type", "text/plain")])
            self._send(pack_frame(FRAME_HEADERS, 0, sid, first_block))
            for i in range(count):
                frag = encode_headers([("x-rz-flood-%d" % i, "v" * 32)])
                flags = FLAG_END_HEADERS if i == count - 1 else 0
                self._send(pack_frame(FRAME_CONTINUATION, flags, sid, frag))
            self._queue_response_body(sid, b"continuation-ok")
            return

        if sname == "huge-max-frame-size":
            size = int(sarg) if (sarg and sarg.isdigit()) else (1024 * 1024)
            big = b"A" * size
            self._send_response_headers(
                sid,
                [(":status", "200"), ("content-type", "application/octet-stream"), ("content-length", str(size))],
                end_stream=False,
            )
            self._queue_response_body(sid, big, bypass_window=True)
            return

        if sname == "slow-window":
            size = int(sarg) if (sarg and sarg.isdigit()) else (256 * 1024)
            payload = (b"0123456789abcdef" * ((size // 16) + 1))[:size]
            self._send_simple(sid, 200, "application/octet-stream", payload)
            return

        if sname == "basic-auth":
            expected = "Basic " + base64.b64encode(
                ("%s:%s" % self.basic_auth_creds).encode("utf-8")
            ).decode("ascii")
            auth_val = _HeadersLookup(regular).get("authorization")
            if auth_val != expected:
                self._send_simple(
                    sid,
                    401,
                    "text/plain",
                    b"Unauthorized",
                    extra_headers=[("www-authenticate", 'Basic realm="rz-h2"')],
                )
            else:
                self._send_simple(sid, 200, "text/plain", b"auth-ok")
            return

        if sname == "rst-log":
            with self.server._rst_lock:
                rst_copy = list(self.server.rst_streams)
            resp = json.dumps({"rst_streams": rst_copy}, sort_keys=True).encode("utf-8")
            self._send_simple(sid, 200, "application/json", resp)
            return

        if sname == "bad-header":
            kind = (sarg or "crlf-cookie").lower()
            ctype = "text/plain"
            resp_body = b"should-not-deliver"
            if kind == "crlf-cookie":
                bad_pair = ("x-rz-val", "ok\r\nSet-Cookie: injected=1")
            elif kind == "split-body":
                ctype = "text/html"
                bad_pair = ("x-rz-split", "ok\r\n\r\n<body>split-injected</body>")
            elif kind == "upper-name":
                bad_pair = ("X-Upper", "1")
            elif kind == "space-name":
                bad_pair = ("bad name", "1")
            elif kind == "nul-name":
                bad_pair = ("bad\x00name", "1")
            elif kind == "colon-name":
                bad_pair = ("bad:name", "1")
            elif kind == "nul-value":
                bad_pair = ("x-rz-nul", "before\x00after")
            else:
                bad_pair = ("x-rz-val", "ok\r\nSet-Cookie: injected=1")
            raw_hdrs = [
                (":status", "200"),
                ("content-type", ctype),
                ("cache-control", "no-store"),
                bad_pair,
            ]
            block = _encode_raw_headers(raw_hdrs)
            self._send(pack_frame(FRAME_HEADERS, FLAG_END_HEADERS, sid, block))
            self._queue_response_body(sid, resp_body)
            return

        # Default ("normal", "max-streams", etc.)
        resp = json.dumps(
            {"ok": True, "scenario": sname, "method": method, "path": full_path, "body_length": len(body)},
            sort_keys=True,
        ).encode("utf-8")
        self._send_simple(sid, 200, "application/json", resp)

    def _serve_static(self, sid: int, req_path: str):
        name = urllib.parse.unquote(req_path).lstrip("/")
        if not name or "/" in name:
            self._send_simple(sid, 404, "text/plain", b"Not Found")
            return
        full = os.path.join(self.server.directory, name)
        if not os.path.isfile(full):
            self._send_simple(sid, 404, "text/plain", b"Not Found")
            return
        with open(full, "rb") as fh:
            raw = fh.read()
        if name.endswith((".htm", ".html")):
            body = inject(raw, name)
            ctype = "text/html"
        elif name.endswith(".js"):
            code = raw.decode("utf-8", "replace").replace("</script", "<\\/script")
            page = (
                '<!DOCTYPE html><html><head><meta charset="utf-8">'
                '<script>window.print = function (s) {'
                'var d = document.getElementById("out");'
                'd.appendChild(document.createTextNode(String(s)));'
                'd.appendChild(document.createTextNode("\\n"));};'
                '</script></head><body><div id="out"></div>'
                '<script>try {\n' + code + '\n} catch (e) {'
                'var d = document.getElementById("out");'
                'd.appendChild(document.createTextNode("UNCAUGHT: " + e));}'
                '</script></body></html>'
            )
            body = inject(page.encode("utf-8"), name)
            ctype = "text/html"
        else:
            body = raw
            ctype = mimetypes.guess_type(name)[0] or "application/octet-stream"
        self._send_simple(sid, 200, ctype, body)


class RZH2Server(RZTlsServer):
    """TLS loopback server supporting ALPN h2 with HTTP/1.1 fallback."""

    def __init__(
        self,
        directory=None,
        certfile=DEFAULT_CERTFILE,
        keyfile=DEFAULT_KEYFILE,
        alpn_protocols=DEFAULT_H2_ALPN,
        default_scenario=None,
        basic_auth_creds=("rzuser", "rzpass"),
        bind_address=("127.0.0.1", 0),
        handler_cls=RZTestRequestHandler,
    ):
        self.default_scenario = default_scenario
        self.basic_auth_creds = basic_auth_creds
        self._rst_lock = threading.Lock()
        self.rst_streams = []
        super().__init__(
            directory=directory,
            certfile=certfile,
            keyfile=keyfile,
            alpn_protocols=alpn_protocols,
            bind_address=bind_address,
            handler_cls=handler_cls,
        )

    def finish_request(self, request, client_address):
        try:
            request.do_handshake()
        except (ssl.SSLError, OSError):
            return
        alpn = None
        try:
            alpn = request.selected_alpn_protocol()
        except (AttributeError, OSError):
            alpn = None
        if alpn == "h2":
            conn_id = self.next_conn_id()
            handler = H2ConnectionHandler(
                request,
                self,
                conn_id,
                default_scenario=self.default_scenario,
                basic_auth_creds=self.basic_auth_creds,
            )
            handler.run()
            return
        # Fallback to HTTP/1.1 handler on RZTlsServer's parent (RZHttpServer).
        super(RZTlsServer, self).finish_request(request, client_address)
