# Copyright (C) 2026 Trinity Desktop Project
"""Reject helper execution unless the private-desktop proof is present."""

import json
import os


def require_private_desktop():
    required = os.environ.get("TDE_HIDPI_ISOLATION_REQUIRED")
    token = os.environ.get("TDE_HIDPI_ISOLATION_TOKEN")
    proof_path = os.environ.get("TDE_HIDPI_ISOLATION_PROOF")
    display = os.environ.get("DISPLAY")
    authority = os.environ.get("XAUTHORITY")
    session_root = os.environ.get("TDE_HIDPI_SESSION_ROOT")
    private_paths = ("HOME", "TDEHOME", "TDETMP", "TDEVARTMP", "XDG_RUNTIME_DIR")
    if (required != "1" or not token or not proof_path or not display or
            not authority or not session_root or os.environ.get("SESSION_MANAGER") or
            os.environ.get("WAYLAND_DISPLAY") or
            os.environ.get("DCOPSERVER", "") != "" or
            not os.environ.get("DBUS_SESSION_BUS_ADDRESS") or
            any(not os.environ.get(name) for name in private_paths)):
        raise SystemExit("fixture must run under run-private-desktop")
    try:
        with open(proof_path, "r", encoding="utf-8") as proof_file:
            proof = json.load(proof_file)
    except (OSError, ValueError) as error:
        raise SystemExit("private desktop proof is unavailable") from error
    if (proof.get("token") != token or proof.get("display") != display or
            proof.get("xauthority") != authority or
            proof.get("session_root") != session_root or
            proof.get("socket_inode") !=
            os.environ.get("TDE_HIDPI_ISOLATION_SOCKET_INODE")):
        raise SystemExit("private desktop proof does not match this process environment")
    root = os.path.realpath(session_root) + os.sep
    if any(not os.path.realpath(os.environ[name]).startswith(root)
           for name in private_paths):
        raise SystemExit("fixture session paths are outside its private root")
