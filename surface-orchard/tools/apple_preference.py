"""Read only an individual Apple preference. Do not coerce strings or numbers."""
from contextlib import ExitStack
import ctypes


def boolean(domain, key, *, scope=None):
    """Effective value by default; specific scopes select the signed-in user."""
    cf = ctypes.CDLL("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")
    ref = ctypes.c_void_p
    string = cf.CFStringCreateWithCString
    string.argtypes, string.restype = (ref, ctypes.c_char_p, ctypes.c_uint32), ref
    if scope is None:
        read = cf.CFPreferencesCopyAppValue
        read.argtypes = (ref, ref)
    elif scope in ("current", "any"):
        read = cf.CFPreferencesCopyValue
        read.argtypes = (ref, ref, ref, ref)
    else:
        raise ValueError("Unknown preference scope")
    read.restype = ref
    release = cf.CFRelease
    release.argtypes, release.restype = (ref,), None
    with ExitStack() as stack:
        args = []
        for field in (key.encode("ascii"), domain.encode("ascii")):
            arg = string(None, field, 0x0600)  # kCFStringEncodingASCII
            if not arg:
                raise ValueError("Cannot create preference key")
            stack.callback(release, arg)
            args.append(arg)
        if scope is not None:
            host = "kCFPreferencesCurrentHost" if scope == "current" else "kCFPreferencesAnyHost"
            args.extend(ref.in_dll(cf, name).value for name in ("kCFPreferencesCurrentUser", host))
        value = read(*args)
        if not value:
            return None
        stack.callback(release, value)
        for flag, name in ((True, "kCFBooleanTrue"), (False, "kCFBooleanFalse")):
            if value == ref.in_dll(cf, name).value:
                return flag
        raise ValueError("Preference is not a Boolean")
