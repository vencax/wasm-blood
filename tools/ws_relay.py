#!/usr/bin/env python3
"""
NotBlood-WASM All-in-One HTTP & WebSocket Multiplayer Relay Server.

Serves static game files over HTTP and multiplexes Bloodbath multiplayer
rooms over WebSocket on the same port (default: 8080) using only the
Python 3 standard library.

Usage:
    python3 tools/ws_relay.py [--port 8080] [--host 0.0.0.0] [--dir .]
"""

import argparse
import asyncio
import base64
import hashlib
import json
import mimetypes
import os
import random
import string
import struct
import time
import urllib.parse
from email.utils import formatdate

WS_MAGIC = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

MIME_OVERRIDES = {
    ".html": "text/html; charset=utf-8",
    ".js": "application/javascript; charset=utf-8",
    ".wasm": "application/wasm",
    ".data": "application/octet-stream",
    ".pk3": "application/octet-stream",
    ".ico": "image/x-icon",
    ".png": "image/png",
    ".json": "application/json; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".rff": "application/octet-stream",
    ".art": "application/octet-stream",
    ".map": "application/octet-stream",
    ".ini": "text/plain; charset=utf-8",
    ".ogg": "audio/ogg",
    ".mp3": "audio/mpeg",
    ".wav": "audio/wav",
    ".mid": "audio/midi",
    ".midi": "audio/midi",
    ".sf2": "application/octet-stream",
    ".zip": "application/zip",
}


class WSConnection:
    """Lightweight RFC 6455 WebSocket connection wrapper over asyncio streams."""

    def __init__(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter, peer_addr: str):
        self.reader = reader
        self.writer = writer
        self.peer_addr = peer_addr
        self.closed = False
        self.room_code = None
        self.peer_id = None  # 0 for host, 1..15 for clients
        self.player_name = "Caleb"

    async def send_frame(self, opcode: int, payload: bytes):
        if self.closed:
            return
        header = bytearray()
        header.append(0x80 | (opcode & 0x0F))
        length = len(payload)
        if length < 126:
            header.append(length)
        elif length < 65536:
            header.append(126)
            header.extend(struct.pack("!H", length))
        else:
            header.append(127)
            header.extend(struct.pack("!Q", length))
        try:
            self.writer.write(header + payload)
            await self.writer.drain()
        except Exception:
            self.closed = True

    async def send_json(self, obj: dict):
        data = json.dumps(obj).encode("utf-8")
        await self.send_frame(0x1, data)

    async def send_binary(self, data: bytes):
        await self.send_frame(0x2, data)

    async def recv_message(self):
        """Returns (opcode, payload_bytes) or (None, None) on EOF/close."""
        fragments = bytearray()
        msg_opcode = None

        while not self.closed:
            try:
                b1, b2 = await self.reader.readexactly(2)
            except (asyncio.IncompleteReadError, ConnectionError, OSError):
                self.closed = True
                return None, None

            fin = bool(b1 & 0x80)
            opcode = b1 & 0x0F
            masked = bool(b2 & 0x80)
            length = b2 & 0x7F

            try:
                if length == 126:
                    raw_len = await self.reader.readexactly(2)
                    length = struct.unpack("!H", raw_len)[0]
                elif length == 127:
                    raw_len = await self.reader.readexactly(8)
                    length = struct.unpack("!Q", raw_len)[0]

                mask_key = await self.reader.readexactly(4) if masked else None
                payload = bytearray(await self.reader.readexactly(length)) if length > 0 else bytearray()
            except (asyncio.IncompleteReadError, ConnectionError, OSError):
                self.closed = True
                return None, None

            if masked and mask_key:
                for i in range(length):
                    payload[i] ^= mask_key[i & 3]

            if opcode == 0x8:  # Close
                self.closed = True
                return None, None
            elif opcode == 0x9:  # Ping -> Pong
                await self.send_frame(0xA, bytes(payload))
                continue
            elif opcode == 0xA:  # Pong
                continue
            elif opcode in (0x1, 0x2):
                msg_opcode = opcode
                fragments.extend(payload)
                if fin:
                    return msg_opcode, bytes(fragments)
            elif opcode == 0x0:
                fragments.extend(payload)
                if fin and msg_opcode is not None:
                    return msg_opcode, bytes(fragments)

        return None, None

    async def close(self):
        if not self.closed:
            self.closed = True
            try:
                self.writer.close()
                await self.writer.wait_closed()
            except Exception:
                pass


class Room:
    def __init__(self, code: str, host: WSConnection, max_players: int, host_name: str):
        self.code = code
        self.host = host
        self.max_players = max(2, min(16, max_players))
        self.host_name = host_name or "Caleb"
        self.peers: dict[int, WSConnection] = {}  # peer_id (1..15) -> WSConnection
        self.locked = False
        self.created_at = time.time()


class RelayServer:
    def __init__(self, root_dir: str, retail_dir: str = None):
        self.root_dir = os.path.abspath(root_dir)
        self.retail_dir = os.path.abspath(retail_dir) if retail_dir else os.path.join(self.root_dir, "retail")
        self.rooms: dict[str, Room] = {}

    def scan_retail_assets(self) -> dict:
        """Scan retail directory for Blood retail files and return JSON-ready manifest."""
        if not os.path.isdir(self.retail_dir):
            return {
                "available": False,
                "folder": os.path.relpath(self.retail_dir, self.root_dir),
                "files": [],
                "totalSize": 0,
                "fileCount": 0,
            }

        valid_exts = {
            ".rff", ".art", ".map", ".ini", ".ogg", ".mp3", ".flac",
            ".wav", ".mid", ".midi", ".sf2", ".def", ".raw", ".dat", ".zip"
        }
        files = []
        total_size = 0

        try:
            entries = sorted(os.listdir(self.retail_dir))
        except OSError:
            entries = []

        for entry in entries:
            fpath = os.path.join(self.retail_dir, entry)
            if not os.path.isfile(fpath):
                continue
            ext = os.path.splitext(entry)[1].lower()
            if ext in valid_exts or entry.upper().startswith("TILES") or entry.upper().startswith("BLOOD"):
                try:
                    size = os.path.getsize(fpath)
                    mtime = os.path.getmtime(fpath)
                except OSError:
                    continue
                files.append({
                    "name": entry.upper(),
                    "filename": entry,
                    "url": f"/retail/{urllib.parse.quote(entry)}",
                    "size": size,
                    "mtime": int(mtime),
                })
                total_size += size

        is_shareware = False
        has_retail_rff = False
        art_tile_count = 0
        for f in files:
            name_u = f["name"]
            if name_u == "BLOOD.RFF":
                if f["size"] < 6 * 1024 * 1024:
                    is_shareware = True
                else:
                    has_retail_rff = True
            elif name_u == "SHARE000.ART":
                is_shareware = True
            elif name_u.startswith("TILES") and name_u.endswith(".ART"):
                art_tile_count += 1

        is_genuine_retail = has_retail_rff and (art_tile_count >= 10)

        return {
            "available": len(files) > 0,
            "folder": os.path.relpath(self.retail_dir, self.root_dir),
            "files": files,
            "totalSize": total_size,
            "fileCount": len(files),
            "isShareware": is_shareware,
            "isGenuineRetail": is_genuine_retail,
        }

    def generate_room_code(self) -> str:
        alphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"
        for _ in range(50):
            code = "".join(random.choice(alphabet) for _ in range(5))
            if code not in self.rooms:
                return code
        return "BLOOD"

    def normalize_room_code(self, raw: str) -> str:
        if not raw:
            return ""
        cleaned = "".join(ch for ch in str(raw).upper() if ch.isalnum() or ch in ("-", "_"))
        return cleaned[:16]

    async def cleanup_connection(self, ws: WSConnection):
        code = ws.room_code
        if not code or code not in self.rooms:
            return
        room = self.rooms[code]
        if ws.peer_id == 0 and room.host is ws:
            print(f"[Relay] Host disconnected from room '{code}', closing room.")
            del self.rooms[code]
            for peer in list(room.peers.values()):
                peer.room_code = None
                peer.peer_id = None
                await peer.send_json({"type": "host_disconnect", "room": code})
        elif ws.peer_id in room.peers and room.peers[ws.peer_id] is ws:
            pid = ws.peer_id
            del room.peers[pid]
            print(f"[Relay] Peer {pid} ({ws.player_name}) disconnected from room '{code}'.")
            if not room.host.closed:
                await room.host.send_json({
                    "type": "peer_disconnect",
                    "peerId": pid,
                    "players": len(room.peers) + 1,
                })
        ws.room_code = None
        ws.peer_id = None

    async def handle_ws_control(self, ws: WSConnection, msg: dict):
        mtype = msg.get("type", "")

        if mtype == "list_rooms":
            room_list = []
            for code, room in list(self.rooms.items()):
                if room.host.closed:
                    await self.cleanup_connection(room.host)
                    continue
                if not room.locked and (len(room.peers) + 1) < room.max_players:
                    room_list.append({
                        "room": code,
                        "hostName": room.host_name,
                        "players": len(room.peers) + 1,
                        "maxPlayers": room.max_players,
                    })
            await ws.send_json({"type": "room_list", "rooms": room_list})

        elif mtype == "host":
            await self.cleanup_connection(ws)
            req_code = self.normalize_room_code(msg.get("room", ""))
            if not req_code:
                req_code = self.generate_room_code()

            existing = self.rooms.get(req_code)
            if existing and not existing.host.closed and existing.host is not ws:
                if len(existing.peers) == 0 and not existing.locked:
                    await existing.host.send_json({"type": "error", "message": "Room replaced by new host"})
                    del self.rooms[req_code]
                else:
                    await ws.send_json({"type": "error", "message": f"Room '{req_code}' is already in use"})
                    return

            max_players = int(msg.get("maxPlayers", 16))
            player_name = str(msg.get("playerName", "Caleb"))[:32]
            ws.player_name = player_name
            ws.room_code = req_code
            ws.peer_id = 0

            room = Room(req_code, ws, max_players, player_name)
            self.rooms[req_code] = room
            print(f"[Relay] Room '{req_code}' hosted by '{player_name}' (max {room.max_players} players)")
            await ws.send_json({
                "type": "hosted",
                "room": req_code,
                "maxPlayers": room.max_players,
                "players": 1,
            })

        elif mtype == "join":
            await self.cleanup_connection(ws)
            req_code = self.normalize_room_code(msg.get("room", ""))
            room = self.rooms.get(req_code)
            if not room or room.host.closed:
                # If only one unlocked room exists and user joined default port "23513", connect to it
                open_rooms = [r for r in self.rooms.values() if not r.host.closed and not r.locked]
                if req_code == "23513" and len(open_rooms) == 1:
                    room = open_rooms[0]
                    req_code = room.code
                else:
                    await ws.send_json({"type": "error", "message": f"Room '{req_code}' not found"})
                    return

            if room.locked:
                await ws.send_json({"type": "error", "message": f"Room '{req_code}' match has already started"})
                return

            if (len(room.peers) + 1) >= room.max_players:
                await ws.send_json({"type": "error", "message": f"Room '{req_code}' is full"})
                return

            assigned_id = None
            for candidate in range(1, 16):
                if candidate not in room.peers:
                    assigned_id = candidate
                    break

            if assigned_id is None:
                await ws.send_json({"type": "error", "message": "No available player slots"})
                return

            player_name = str(msg.get("playerName", "Cultist"))[:32]
            ws.player_name = player_name
            ws.room_code = req_code
            ws.peer_id = assigned_id
            room.peers[assigned_id] = ws

            total_players = len(room.peers) + 1
            print(f"[Relay] '{player_name}' joined room '{req_code}' as peer {assigned_id} ({total_players}/{room.max_players})")

            await ws.send_json({
                "type": "joined",
                "room": req_code,
                "peerId": assigned_id,
                "hostName": room.host_name,
                "players": total_players,
                "maxPlayers": room.max_players,
            })
            await room.host.send_json({
                "type": "peer_connect",
                "peerId": assigned_id,
                "playerName": player_name,
                "players": total_players,
                "maxPlayers": room.max_players,
            })

        elif mtype == "lock_room":
            if ws.room_code and ws.room_code in self.rooms and ws.peer_id == 0:
                self.rooms[ws.room_code].locked = True
                print(f"[Relay] Room '{ws.room_code}' locked (match starting with {len(self.rooms[ws.room_code].peers) + 1} players)")

        elif mtype == "leave":
            await self.cleanup_connection(ws)
            await ws.send_json({"type": "left"})

    async def handle_ws_binary(self, ws: WSConnection, data: bytes):
        if len(data) < 2 or not ws.room_code:
            return
        room = self.rooms.get(ws.room_code)
        if not room:
            return

        target = data[0]
        channel = data[1]
        payload = data[2:]

        if ws.peer_id == 0:
            # From Host -> target peer (1..7) or broadcast (0 or 0xFF)
            frame = bytes([0, channel]) + payload
            if target == 0 or target == 0xFF:
                for peer in list(room.peers.values()):
                    if not peer.closed:
                        await peer.send_binary(frame)
            else:
                peer = room.peers.get(target)
                if peer and not peer.closed:
                    await peer.send_binary(frame)
        else:
            # From Client -> Host
            if not room.host.closed:
                frame = bytes([ws.peer_id, channel]) + payload
                await room.host.send_binary(frame)

    async def handle_websocket(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter, headers: dict, peer_addr: str):
        key = headers.get("sec-websocket-key", "")
        if not key:
            writer.close()
            return

        accept_raw = hashlib.sha1((key + WS_MAGIC).encode("ascii")).digest()
        accept_val = base64.b64encode(accept_raw).decode("ascii")

        response = (
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            f"Sec-WebSocket-Accept: {accept_val}\r\n"
            "\r\n"
        )
        writer.write(response.encode("ascii"))
        await writer.drain()

        ws = WSConnection(reader, writer, peer_addr)
        try:
            while not ws.closed:
                opcode, payload = await ws.recv_message()
                if opcode is None:
                    break
                if opcode == 0x1:  # Text (JSON control)
                    try:
                        msg = json.loads(payload.decode("utf-8"))
                        await self.handle_ws_control(ws, msg)
                    except Exception as e:
                        print(f"[Relay] JSON error from {peer_addr}: {e}")
                elif opcode == 0x2:  # Binary packet
                    await self.handle_ws_binary(ws, payload)
        finally:
            await self.cleanup_connection(ws)
            await ws.close()

    async def handle_http(self, writer: asyncio.StreamWriter, method: str, raw_path: str, headers: dict):
        if method not in ("GET", "HEAD"):
            await self.send_http_error(writer, 405, "Method Not Allowed")
            return

        parsed = urllib.parse.urlsplit(raw_path)
        rel_path = urllib.parse.unquote(parsed.path)

        # Dynamic API endpoint for retail assets manifest
        if rel_path == "/api/retail-assets":
            assets = self.scan_retail_assets()
            body = json.dumps(assets, indent=2).encode("utf-8")
            resp_headers = [
                "HTTP/1.1 200 OK",
                f"Date: {formatdate(timeval=None, localtime=False, usegmt=True)}",
                "Content-Type: application/json; charset=utf-8",
                f"Content-Length: {len(body)}",
                "Cache-Control: no-cache",
                "Access-Control-Allow-Origin: *",
                "Connection: close",
                "\r\n",
            ]
            try:
                writer.write("\r\n".join(resp_headers).encode("ascii"))
                if method == "GET":
                    writer.write(body)
                await writer.drain()
            except Exception:
                pass
            return

        if rel_path == "/" or rel_path == "":
            rel_path = "/index.html"

        # Prevent directory traversal
        norm_rel = os.path.normpath(rel_path.lstrip("/"))
        if norm_rel.startswith(".."):
            await self.send_http_error(writer, 403, "Forbidden")
            return

        # Route /retail/... to retail_dir, everything else to root_dir
        if rel_path.startswith("/retail/"):
            sub_file = rel_path[len("/retail/"):]
            norm_sub = os.path.normpath(sub_file)
            if norm_sub.startswith(".."):
                await self.send_http_error(writer, 403, "Forbidden")
                return
            full_path = os.path.join(self.retail_dir, norm_sub)
        else:
            full_path = os.path.join(self.root_dir, norm_rel)

        if os.path.isdir(full_path):
            full_path = os.path.join(full_path, "index.html")

        if not os.path.isfile(full_path):
            await self.send_http_error(writer, 404, "Not Found")
            return

        ext = os.path.splitext(full_path)[1].lower()
        content_type = MIME_OVERRIDES.get(ext) or mimetypes.guess_type(full_path)[0] or "application/octet-stream"

        try:
            st = os.stat(full_path)
            file_size = st.st_size
            etag = f'"{st.st_mtime_ns:x}-{file_size:x}"'
            last_modified = formatdate(timeval=st.st_mtime, localtime=False, usegmt=True)
            cache_control = "no-cache" if ext in (".html", ".htm") else "public, max-age=3600"
            resp_headers = [
                "HTTP/1.1 200 OK",
                f"Date: {formatdate(timeval=None, localtime=False, usegmt=True)}",
                f"Content-Type: {content_type}",
                f"Content-Length: {file_size}",
                f"Last-Modified: {last_modified}",
                f"ETag: {etag}",
                f"Cache-Control: {cache_control}",
                "Access-Control-Allow-Origin: *",
                "Connection: close",
                "\r\n",
            ]
            writer.write("\r\n".join(resp_headers).encode("ascii"))
            await writer.drain()

            if method == "GET":
                with open(full_path, "rb") as f:
                    while True:
                        chunk = f.read(65536)
                        if not chunk:
                            break
                        writer.write(chunk)
                        await writer.drain()
        except (ConnectionError, OSError):
            pass

    async def send_http_error(self, writer: asyncio.StreamWriter, code: int, message: str):
        body = f"<h1>{code} {message}</h1>".encode("utf-8")
        resp = (
            f"HTTP/1.1 {code} {message}\r\n"
            "Content-Type: text/html; charset=utf-8\r\n"
            f"Content-Length: {len(body)}\r\n"
            "Connection: close\r\n"
            "\r\n"
        ).encode("ascii") + body
        try:
            writer.write(resp)
            await writer.drain()
        except Exception:
            pass

    async def handle_client(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter):
        peer = writer.get_extra_info("peername")
        peer_addr = f"{peer[0]}:{peer[1]}" if peer else "unknown"
        try:
            req_line_raw = await asyncio.wait_for(reader.readline(), timeout=15.0)
            if not req_line_raw:
                writer.close()
                return
            req_line = req_line_raw.decode("latin-1").strip()
            parts = req_line.split(" ")
            if len(parts) < 2:
                writer.close()
                return
            method, path = parts[0].upper(), parts[1]

            headers = {}
            while True:
                line_raw = await asyncio.wait_for(reader.readline(), timeout=15.0)
                if not line_raw or line_raw in (b"\r\n", b"\n"):
                    break
                line = line_raw.decode("latin-1").strip()
                if ":" in line:
                    k, v = line.split(":", 1)
                    headers[k.strip().lower()] = v.strip()

            if headers.get("upgrade", "").lower() == "websocket":
                await self.handle_websocket(reader, writer, headers, peer_addr)
            else:
                await self.handle_http(writer, method, path, headers)
        except Exception:
            pass
        finally:
            try:
                writer.close()
                await writer.wait_closed()
            except Exception:
                pass


async def main():
    parser = argparse.ArgumentParser(description="NotBlood-WASM HTTP + WebSocket Multiplayer Relay Server")
    parser.add_argument("--host", default="0.0.0.0", help="Bind address (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=8080, help="Port to listen on (default: 8080)")
    parser.add_argument("--dir", default=".", help="Root directory for static HTTP files (default: .)")
    parser.add_argument("--retail-dir", default=None, help="Directory containing retail game assets (default: <dir>/retail)")
    args = parser.parse_args()

    relay = RelayServer(args.dir, args.retail_dir)
    assets = relay.scan_retail_assets()
    if assets["available"]:
        if assets.get("isShareware"):
            assets_status = f"Shareware files detected ({assets['fileCount']} files, {assets['totalSize'] / (1024 * 1024):.1f} MB - retail BLOOD.RFF needed for Ep 2–4)"
        elif assets.get("isGenuineRetail"):
            assets_status = f"Genuine Retail Blood ({assets['fileCount']} files, {assets['totalSize'] / (1024 * 1024):.1f} MB - all episodes unlocked)"
        else:
            assets_status = f"Found {assets['fileCount']} files ({assets['totalSize'] / (1024 * 1024):.1f} MB)"
    else:
        assets_status = f"No files found in {os.path.relpath(relay.retail_dir, relay.root_dir)}/ (using shareware)"

    server = await asyncio.start_server(relay.handle_client, args.host, args.port)
    print(f"============================================================")
    print(f" NotBlood-WASM Server + Bloodbath Multiplayer Relay")
    print(f" HTTP Game URL : http://localhost:{args.port}/")
    print(f" WS Relay URL  : ws://localhost:{args.port}/ws")
    print(f" Retail Assets : {relay.retail_dir} [{assets_status}]")
    print(f"============================================================")
    async with server:
        await server.serve_forever()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        print("\n[Relay] Server stopped.")
