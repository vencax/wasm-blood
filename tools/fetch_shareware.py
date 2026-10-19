#!/usr/bin/env python3
"""
Automated downloader and unpacker for Blood Shareware Episode 1 assets.
Extracts official shareware files into build/shareware for WebAssembly bundling.
"""

import os
import sys
import struct
import shutil
import urllib.request
import zipfile
import subprocess

SHAREWARE_URL = "https://www.dosgamesarchive.com/file.php?id=857"
REFERER_URL = "https://www.dosgamesarchive.com/file/blood/blood111"

REQUIRED_FILES = [
    "BLOOD.INI",
    "BLOOD.RFF",
    "GUI.RFF",
    "SOUNDS.RFF",
    "SURFACE.DAT",
    "TABLES.DAT",
    "TILES000.ART",
    "VOXEL.DAT",
    "notblood.pk3",
]

def compile_unpacker(tools_dir):
    unpacker_bin = os.path.join(tools_dir, "blast_unpack")
    if os.path.exists(unpacker_bin) and os.access(unpacker_bin, os.X_OK):
        return unpacker_bin

    src1 = os.path.join(tools_dir, "blast_unpack.c")
    src2 = os.path.join(tools_dir, "blast.c")
    print(f"Compiling DCL unpacker {unpacker_bin}...")
    cc = os.environ.get("CC", "gcc")
    cmd = [cc, "-O2", src1, src2, "-o", unpacker_bin]
    res = subprocess.run(cmd)
    if res.returncode != 0:
        raise RuntimeError("Failed to compile blast_unpack tool")
    return unpacker_bin

def fetch_and_unpack(dest_dir):
    os.makedirs(dest_dir, exist_ok=True)

    # Check if all required files already exist
    all_present = True
    for f in REQUIRED_FILES:
        target = os.path.join(dest_dir, f)
        if not os.path.exists(target) or os.path.getsize(target) == 0:
            all_present = False
            break

    if all_present:
        print(f"All required shareware files already present in {dest_dir}.")
        return

    repo_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    tools_dir = os.path.join(repo_root, "tools")
    unpacker_bin = compile_unpacker(tools_dir)

    temp_cache = os.path.join(dest_dir, ".cache")
    os.makedirs(temp_cache, exist_ok=True)
    zip_path = os.path.join(temp_cache, "blood111.zip")

    if not os.path.exists(zip_path) or os.path.getsize(zip_path) < 10000000:
        print(f"Downloading Blood shareware archive from {SHAREWARE_URL}...")
        req = urllib.request.Request(
            SHAREWARE_URL,
            headers={
                "User-Agent": "Mozilla/5.0 (X11; Linux x86_64)",
                "Referer": REFERER_URL,
            }
        )
        with urllib.request.urlopen(req) as resp, open(zip_path, "wb") as out:
            shutil.copyfileobj(resp, out)
        print(f"Downloaded {os.path.getsize(zip_path)} bytes.")

    shr_path = os.path.join(temp_cache, "SHARE.SHR")
    if not os.path.exists(shr_path):
        print("Extracting SHARE.SHR from blood.exe SFX...")
        with zipfile.ZipFile(zip_path, "r") as z1:
            exe_data = z1.read("blood.exe")
            import io
            with zipfile.ZipFile(io.BytesIO(exe_data), "r") as z2:
                with open(shr_path, "wb") as out:
                    out.write(z2.read("SHARE.SHR"))

    print(f"Parsing SHARE.SHR ({os.path.getsize(shr_path)} bytes)...")
    with open(shr_path, "rb") as f:
        data = f.read()

    pos = 58
    extracted_count = 0
    while pos < len(data) - 168:
        fname_raw = data[pos:pos+128].rstrip(b"\x00")
        if not fname_raw:
            break
        fname = fname_raw.split(b"\x00")[0].decode("ascii", "replace").upper().strip()
        flags, ftime, csize, usize = struct.unpack("<IIII", data[pos+128:pos+144])
        dcl_start = pos + 168
        out_file = os.path.join(dest_dir, fname)

        # Decompress using blast_unpack
        cmd = [unpacker_bin, shr_path, str(dcl_start), str(csize), out_file]
        res = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if res.returncode == 0:
            extracted_count += 1
            print(f"  [OK] {fname} ({os.path.getsize(out_file)} bytes)")
        else:
            print(f"  [FAIL] {fname} (error code {res.returncode})")

        pos = pos + 168 + csize

    print(f"Extracted {extracted_count} files from SHARE.SHR.")

    # Blood shareware 1.11 stores tiles in SHARE000.ART
    share000 = os.path.join(dest_dir, "SHARE000.ART")
    tiles000 = os.path.join(dest_dir, "TILES000.ART")
    if os.path.exists(share000) and not os.path.exists(tiles000):
        print("Copying SHARE000.ART -> TILES000.ART...")
        shutil.copyfile(share000, tiles000)

    # Copy notblood.pk3 from repo root
    pk3_src = os.path.join(repo_root, "notblood.pk3")
    pk3_dest = os.path.join(dest_dir, "notblood.pk3")
    if os.path.exists(pk3_src) and not os.path.exists(pk3_dest):
        print("Copying notblood.pk3 into game data directory...")
        shutil.copyfile(pk3_src, pk3_dest)

    # Final check
    missing = [f for f in REQUIRED_FILES if not os.path.exists(os.path.join(dest_dir, f))]
    if missing:
        print(f"Warning: Missing required files: {missing}")
    else:
        print("All required shareware assets are successfully prepared!")

if __name__ == "__main__":
    dest = sys.argv[1] if len(sys.argv) > 1 else "build/shareware"
    fetch_and_unpack(dest)
