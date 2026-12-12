"""Apply RGB666 resistor-order correction to the DPI CRTC only (native X11)."""
import ctypes as C


class Resources(C.Structure):
    _fields_ = [('timestamp', C.c_ulong), ('config_timestamp', C.c_ulong),
                ('ncrtc', C.c_int), ('crtcs', C.POINTER(C.c_ulong)),
                ('noutput', C.c_int), ('outputs', C.POINTER(C.c_ulong)),
                ('nmode', C.c_int), ('modes', C.c_void_p)]


class Output(C.Structure):
    _fields_ = [('timestamp', C.c_ulong), ('crtc', C.c_ulong), ('name', C.c_char_p),
                ('name_length', C.c_int), ('mm_width', C.c_ulong), ('mm_height', C.c_ulong),
                ('connection', C.c_ushort), ('subpixel', C.c_ushort),
                ('ncrtc', C.c_int), ('crtcs', C.POINTER(C.c_ulong)),
                ('nclone', C.c_int), ('clones', C.POINTER(C.c_ulong)),
                ('nmode', C.c_int), ('npreferred', C.c_int), ('modes', C.POINTER(C.c_ulong))]


class Gamma(C.Structure):
    _fields_ = [('size', C.c_int), ('red', C.POINTER(C.c_ushort)),
                ('green', C.POINTER(C.c_ushort)), ('blue', C.POINTER(C.c_ushort))]


def reverse6(n):
    return int(f'{n:06b}'[::-1], 2)


def table(reverse, size=1024):
    if reverse:
        return [(reverse6(i * 64 // size) << 2) * 257 for i in range(size)]
    return [round(i * 65535 / (size - 1)) for i in range(size)]


def _access(output_name, reverse=None):
    x = C.CDLL('libX11.so.6')
    rr = C.CDLL('libXrandr.so.2')
    x.XOpenDisplay.argtypes = [C.c_char_p]
    x.XOpenDisplay.restype = C.c_void_p
    x.XDefaultRootWindow.argtypes = [C.c_void_p]
    x.XDefaultRootWindow.restype = C.c_ulong
    x.XSync.argtypes = [C.c_void_p, C.c_int]
    x.XCloseDisplay.argtypes = [C.c_void_p]
    rr.XRRGetScreenResourcesCurrent.argtypes = [C.c_void_p, C.c_ulong]
    rr.XRRGetScreenResourcesCurrent.restype = C.POINTER(Resources)
    rr.XRRFreeScreenResources.argtypes = [C.POINTER(Resources)]
    rr.XRRGetOutputInfo.argtypes = [C.c_void_p, C.POINTER(Resources), C.c_ulong]
    rr.XRRGetOutputInfo.restype = C.POINTER(Output)
    rr.XRRFreeOutputInfo.argtypes = [C.POINTER(Output)]
    rr.XRRGetCrtcGammaSize.argtypes = [C.c_void_p, C.c_ulong]
    rr.XRRGetCrtcGammaSize.restype = C.c_int
    rr.XRRGetCrtcGamma.argtypes = [C.c_void_p, C.c_ulong]
    rr.XRRGetCrtcGamma.restype = C.POINTER(Gamma)
    rr.XRRAllocGamma.argtypes = [C.c_int]
    rr.XRRAllocGamma.restype = C.POINTER(Gamma)
    rr.XRRSetCrtcGamma.argtypes = [C.c_void_p, C.c_ulong, C.POINTER(Gamma)]
    rr.XRRFreeGamma.argtypes = [C.POINTER(Gamma)]
    d = x.XOpenDisplay(None)
    if not d:
        raise ValueError('Native X11 display unavailable for DPI color correction.')
    resources = None
    gamma = None
    try:
        resources = rr.XRRGetScreenResourcesCurrent(d, x.XDefaultRootWindow(d))
        if not resources:
            raise ValueError('Could not read X11 display resources.')
        outputs = {}
        for i in range(resources.contents.noutput):
            info = rr.XRRGetOutputInfo(d, resources, resources.contents.outputs[i])
            if info:
                outputs[info.contents.name[:info.contents.name_length].decode()] = info.contents.crtc
                rr.XRRFreeOutputInfo(info)
        crtc = outputs.get(output_name, 0)
        if not crtc:
            raise ValueError('Output has no active CRTC: ' + output_name)
        if reverse is not None:
            if not output_name.upper().startswith('DPI'):
                raise ValueError('Resistor correction may only be applied to DPI.')
            if any('HDMI' in name.upper() and value == crtc for name, value in outputs.items()):
                raise ValueError('Refusing correction on a CRTC shared with HDMI.')
            size = rr.XRRGetCrtcGammaSize(d, crtc)
            if size < 256 or size % 64:
                raise ValueError('Exact DAC correction requires at least 256 lookup entries, divisible by 64.')
            gamma = rr.XRRAllocGamma(size)
            if not gamma:
                raise ValueError('Could not allocate output lookup table.')
            values = table(reverse, size)
            for channel in (gamma.contents.red, gamma.contents.green, gamma.contents.blue):
                for i, value in enumerate(values):
                    channel[i] = value
            rr.XRRSetCrtcGamma(d, crtc, gamma)
            x.XSync(d, 0)
            rr.XRRFreeGamma(gamma)
            gamma = None
        gamma = rr.XRRGetCrtcGamma(d, crtc)
        if not gamma:
            raise ValueError('Could not verify output lookup table.')
        result = [list(channel[:gamma.contents.size]) for channel in
                  (gamma.contents.red, gamma.contents.green, gamma.contents.blue)]
        if reverse is not None and any(channel != table(reverse, len(channel)) for channel in result):
            raise ValueError('Output lookup table readback did not match requested correction.')
        return result
    finally:
        if gamma:
            rr.XRRFreeGamma(gamma)
        if resources:
            rr.XRRFreeScreenResources(resources)
        x.XCloseDisplay(d)


def apply(output_name, reverse):
    return _access(output_name, reverse)


def read(output_name):
    return _access(output_name)
