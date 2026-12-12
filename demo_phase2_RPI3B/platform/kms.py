#!/usr/bin/env python3
"""The display controller (DRM/KMS) as the direct-to-display program sees it.

  python3 platform/kms.py                      the CRT's device, its CRTCs and colour tables
  python3 platform/kms.py --expect reverse     exit 0 only if the CRT's CRTC carries that table
  python3 platform/kms.py --find               print the CRT's device (/dev/dri/cardN)

The CRT is the connected DPI output (the GPIO adapter board). Its card number
can change from one boot to the next (the Pi 5 has three cards), so the
launcher asks here instead of naming one. Reading works while X or the
presentation owns the display; it is how the colour table X loaded on the
Pi 3B+ was checked against the one the direct-to-display program loads.
Tables are compared with platform/dac_gamma.py's (reverse: each channel's six
bits reversed, for the Pi 3B+ board with reversed resistors; identity).
"""
import ctypes as C
import glob
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from dac_gamma import table  # noqa: E402  (the table X was given)

CONNECTOR_DPI = 17          # DRM_MODE_CONNECTOR_DPI
CONNECTED = 1               # DRM_MODE_CONNECTED


class ModeInfo(C.Structure):
    _fields_ = [('clock', C.c_uint32), ('hdisplay', C.c_uint16), ('hsync_start', C.c_uint16),
                ('hsync_end', C.c_uint16), ('htotal', C.c_uint16), ('hskew', C.c_uint16),
                ('vdisplay', C.c_uint16), ('vsync_start', C.c_uint16), ('vsync_end', C.c_uint16),
                ('vtotal', C.c_uint16), ('vscan', C.c_uint16), ('vrefresh', C.c_uint32),
                ('flags', C.c_uint32), ('type', C.c_uint32), ('name', C.c_char * 32)]


class Resources(C.Structure):
    _fields_ = [('count_fbs', C.c_int), ('fbs', C.POINTER(C.c_uint32)),
                ('count_crtcs', C.c_int), ('crtcs', C.POINTER(C.c_uint32)),
                ('count_connectors', C.c_int), ('connectors', C.POINTER(C.c_uint32)),
                ('count_encoders', C.c_int), ('encoders', C.POINTER(C.c_uint32)),
                ('min_width', C.c_uint32), ('max_width', C.c_uint32),
                ('min_height', C.c_uint32), ('max_height', C.c_uint32)]


class Connector(C.Structure):
    _fields_ = [('connector_id', C.c_uint32), ('encoder_id', C.c_uint32), ('connector_type', C.c_uint32),
                ('connector_type_id', C.c_uint32), ('connection', C.c_int), ('mmWidth', C.c_uint32),
                ('mmHeight', C.c_uint32), ('subpixel', C.c_int), ('count_modes', C.c_int),
                ('modes', C.POINTER(ModeInfo)), ('count_props', C.c_int), ('props', C.POINTER(C.c_uint32)),
                ('prop_values', C.POINTER(C.c_uint64)), ('count_encoders', C.c_int),
                ('encoders', C.POINTER(C.c_uint32))]


class Crtc(C.Structure):
    _fields_ = [('crtc_id', C.c_uint32), ('buffer_id', C.c_uint32), ('x', C.c_uint32), ('y', C.c_uint32),
                ('width', C.c_uint32), ('height', C.c_uint32), ('mode_valid', C.c_int),
                ('mode', ModeInfo), ('gamma_size', C.c_int)]


def _drm():
    drm = C.CDLL('libdrm.so.2')
    drm.drmModeGetResources.restype = C.POINTER(Resources)
    drm.drmModeGetResources.argtypes = [C.c_int]
    drm.drmModeFreeResources.argtypes = [C.POINTER(Resources)]
    drm.drmModeGetConnector.restype = C.POINTER(Connector)
    drm.drmModeGetConnector.argtypes = [C.c_int, C.c_uint32]
    drm.drmModeFreeConnector.argtypes = [C.POINTER(Connector)]
    drm.drmModeGetCrtc.restype = C.POINTER(Crtc)
    drm.drmModeGetCrtc.argtypes = [C.c_int, C.c_uint32]
    drm.drmModeFreeCrtc.argtypes = [C.POINTER(Crtc)]
    drm.drmModeCrtcGetGamma.argtypes = [C.c_int, C.c_uint32, C.c_uint32] + [C.POINTER(C.c_uint16)] * 3
    return drm


def find_card():
    """The /dev/dri/card* with a connected DPI output, or None."""
    drm = _drm()
    for device in sorted(glob.glob('/dev/dri/card*')):
        try:
            fd = os.open(device, os.O_RDWR)
        except OSError:
            continue
        try:
            res = drm.drmModeGetResources(fd)
            if not res:
                continue
            try:
                for i in range(res.contents.count_connectors):
                    con = drm.drmModeGetConnector(fd, res.contents.connectors[i])
                    if not con:
                        continue
                    found = con.contents.connector_type == CONNECTOR_DPI and con.contents.connection == CONNECTED
                    drm.drmModeFreeConnector(con)
                    if found:
                        return device
            finally:
                drm.drmModeFreeResources(res)
        finally:
            os.close(fd)
    return None


def read(device):
    """Every CRTC of the device: id, whether it shows a frame, its mode and colour table."""
    drm = _drm()
    fd = os.open(device, os.O_RDWR)
    crtcs = []
    try:
        res = drm.drmModeGetResources(fd)
        if not res:
            raise OSError('not a display device: ' + device)
        try:
            for i in range(res.contents.count_crtcs):
                crtc = drm.drmModeGetCrtc(fd, res.contents.crtcs[i])
                if not crtc:
                    continue
                c = crtc.contents
                entry = dict(id=c.crtc_id, active=bool(c.mode_valid and c.buffer_id),
                             mode='%dx%d@%d' % (c.mode.hdisplay, c.mode.vdisplay, c.mode.vrefresh) if c.mode_valid else '-',
                             size=c.gamma_size, lut=None)
                drm.drmModeFreeCrtc(crtc)
                if entry['size'] > 0:
                    channels = [(C.c_uint16 * entry['size'])() for _ in range(3)]
                    if drm.drmModeCrtcGetGamma(fd, entry['id'], entry['size'], *channels) == 0:
                        entry['lut'] = [list(ch) for ch in channels]
                crtcs.append(entry)
        finally:
            drm.drmModeFreeResources(res)
    finally:
        os.close(fd)
    return crtcs


def describe(lut):
    if lut is None:
        return 'no table'
    size = len(lut[0])
    for name, reverse in (('reverse', True), ('identity', False)):
        if all(channel == table(reverse, size) for channel in lut):
            return name
    return 'other (first entries %s)' % lut[0][:6]


def main():
    args = sys.argv[1:]
    if '--find' in args:
        card = find_card()
        print(card or '')
        return 0 if card else 1
    expect = None
    if '--expect' in args:
        expect = args[args.index('--expect') + 1]
        del args[args.index('--expect'):args.index('--expect') + 2]
    device = args[0] if args else find_card()
    if not device:
        print('No connected DPI output on any /dev/dri/card*')
        return 1
    status = 1 if expect else 0
    for crtc in read(device):
        kind = describe(crtc['lut'])
        print('%s crtc %d %s mode %s gamma_size %d table %s' % (
            device, crtc['id'], 'active' if crtc['active'] else 'idle', crtc['mode'], crtc['size'], kind))
        if expect and crtc['active'] and kind == expect:
            status = 0
    return status


if __name__ == '__main__':
    sys.exit(main())
