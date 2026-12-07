Place your original retail Blood (One Unit: Whole Blood) game files here:
- BLOOD.RFF                 (~55–75 MB, full retail version — NOT the 3.5 MB Shareware file!)
- SOUNDS.RFF                (~14 MB)
- GUI.RFF                   (~7 KB)
- TILES000.ART through TILES017.ART (all 18 ART files; shareware only has SHARE000.ART)
- BLOOD.INI                 (retail INI with uncommented Episode 2–4 maps)
- CRYPTIC.INI               (optional, for Cryptic Passage)
- CP01.MAP through CP10.MAP (optional)
- CPSND.RFF                 (optional)
- blood02.ogg through blood09.ogg (optional, CD audio tracks)

IMPORTANT NOTE ON SHAREWARE VS RETAIL:
Blood Shareware v1.11 only contains Episode 1 ("The Way of All Flesh").
Episodes 2–4 ("Even Death May Die", "Farewell to Arms", "Dead Reckoning") require the
full retail game's BLOOD.RFF (~55–75 MB) and the full TILES000.ART–TILES017.ART set.
If only shareware files are placed here, NotBlood will safely run Episode 1 and lock
retail-only episodes to prevent crashes.

When you run:
    python3 tools/ws_relay.py

The server will automatically detect these files and host them via HTTP.
Players loading the web version will automatically synchronize them into browser storage (IndexedDB)
and play the full retail version with all episodes unlocked.
