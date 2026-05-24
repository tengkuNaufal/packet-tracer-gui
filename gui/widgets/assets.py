"""Cached loaders for the PNG assets shipped in ``gui/assets``."""

from __future__ import annotations

from pathlib import Path
from typing import Dict, Optional

from PyQt5.QtCore import Qt
from PyQt5.QtGui import QPixmap


_ASSETS_DIR = Path(__file__).resolve().parent.parent / "assets"

_PIXMAP_CACHE: Dict[str, QPixmap] = {}


def asset_path(name: str) -> Path:
    return _ASSETS_DIR / name


def load_pixmap(name: str) -> Optional[QPixmap]:
    """Return a cached :class:`QPixmap` for ``name`` (e.g. ``"PC.png"``)."""
    if name in _PIXMAP_CACHE:
        return _PIXMAP_CACHE[name]
    path = asset_path(name)
    if not path.exists():
        return None
    pix = QPixmap(str(path))
    if pix.isNull():
        return None
    _PIXMAP_CACHE[name] = pix
    return pix


def scaled_pixmap(name: str, size: int) -> Optional[QPixmap]:
    """Return a copy of ``name`` scaled to ``size``x``size``."""
    pix = load_pixmap(name)
    if pix is None:
        return None
    return pix.scaled(size, size,
                      Qt.KeepAspectRatio,
                      Qt.SmoothTransformation)


# Device-subtype -> PNG filename. Subtypes that share an artwork (e.g. PC and
# Laptop both use PC.png until we get a dedicated laptop image) map to the
# same asset on purpose.
DEVICE_ICONS: Dict[str, str] = {
    "host":         "PC.png",
    "pc":           "PC.png",
    "laptop":       "Laptop.png",
    "server":       "Server.png",
    "http_server":  "Server.png",
    "dns_server":   "Server.png",
    "dhcp_server":  "Server.png",
    "switch":       "Switch.png",
    "hub":          "Hub.png",
    "router":       "Router.png",
    "firewall":     "Firewall.png",
    "nat":          "Router.png",
    "cloud":        "Router.png",   # placeholder until we add cloud.png
}


# Protocol -> packet PNG. Matches the CLAUDE.md packet colour palette.
PACKET_ICONS: Dict[str, str] = {
    "arp":      "MessageYellow.png",
    "ethernet": "MessageYellow.png",

    "ipv4":     "MessageBlue.png",
    "ip":       "MessageBlue.png",
    "tcp":      "MessageBlue.png",

    "icmp":     "MessageGreen.png",
    "rip":      "MessageGreen.png",

    "udp":      "MessagePurple.png",

    "dhcp":     "MessageOrange.png",
    "dns":      "MessagePink.png",
    "http":     "MessageCyan.png",
    "error":    "MessageRed.png",
}


def device_icon(subtype: str, size: int = 56) -> Optional[QPixmap]:
    asset = DEVICE_ICONS.get(subtype.lower())
    if asset is None:
        return None
    return scaled_pixmap(asset, size)


def packet_icon(protocol: str, size: int = 28) -> Optional[QPixmap]:
    asset = PACKET_ICONS.get(protocol.lower())
    if asset is None:
        return scaled_pixmap("MessageBlue.png", size)
    return scaled_pixmap(asset, size)
