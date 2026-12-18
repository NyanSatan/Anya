import os
from ctypes import *

from .exceptions import *
from .debug import *
from . import KBAG_SIZE

class AnyaBackend(Structure):
    _fields_ = [
        ("open", CFUNCTYPE(c_int, POINTER(c_void_p), c_void_p, POINTER(c_bool))),
        ("quiesce", CFUNCTYPE(c_int, POINTER(c_void_p))),
        ("decrypt", CFUNCTYPE(c_int, c_void_p, c_void_p, c_void_p, c_size_t, c_bool)),
        ("print", CFUNCTYPE(c_int, c_void_p))
    ]

class AnyaGenericDevice:
    def __init__(self, backend: AnyaBackend, arg = None):
        self.connected = False
        self.sep = False

        if not c_api.loaded:
            raise AnyaBackendError("call \"c_api_load()\" before using this API")

        self.backend = backend
        self.arg = arg
        self._connection = c_void_p(0)

    def connect(self):
        sep = c_bool(0)
        ret = self.backend.open(byref(self._connection), self.arg, byref(sep))

        if ret != 0:
            raise AnyaError(c_api.anya_strerror(ret).decode())

        self.sep = bool(sep.value)
        self.connected = True

    def disconnect(self):
        # not really possible to fail here
        self.backend.quiesce(byref(self._connection))
        self.connected = False

    def print_device(self):
        sys.stderr.flush()
        self.backend.print(self._connection)
        sys.stderr.flush()

    def decrypt_kbags(self, kbags: list[bytes], sep: bool = False) -> list[bytes]:
        all_kbags = b''.join(kbags)

        ret = self.backend.decrypt(self._connection, all_kbags, all_kbags, len(kbags), sep)

        if ret != 0:
            raise AnyaError(c_api.anya_strerror(ret).decode())

        result = list()

        for i in range(len(kbags)):
            result.append(all_kbags[i * KBAG_SIZE : (i + 1) * KBAG_SIZE])

        return result

    def decrypt_kbag(self, kbag: bytes, sep: bool = False) -> bytes:
        return self.decrypt_kbags([kbag], sep)[0]

    def __del__(self):
        if self.connected:
            self.disconnect()

def AnyaDevice(args) -> object:
    c_api = c_api_load()

    if not args.probe:
        backend = c_api.usbdfu_backend
        arg = c_void_p(args.ecid)
    else:
        backend = c_api.jtag_backend
        arg = c_char_p(args.probe.encode())

    return AnyaGenericDevice(backend, arg)

LIBANYA_ENV_VAR = "LIBANYA"
LIBANYA_NAME    = "libanya.dylib"

class AnyaCAPI:
    def __init__(self):
        self.loaded = False

    def load(self):
        env = os.environ.get(LIBANYA_ENV_VAR)
        if env:
            try:
                self._backend = CDLL(env)
            except OSError:
                raise AnyaBackendError("couldn't load backend library from LIBANYA env variable")
        else:
            try:
                self._backend = CDLL(LIBANYA_NAME)
            except OSError:
                raise AnyaBackendError("couldn't load backend library neither from ./libanya.dylib, nor via LIBANYA env variable")

        self.usbdfu_backend = AnyaBackend.from_address(cast(self._backend.anya_usbdfu_backend, c_void_p).value)
        self.jtag_backend = AnyaBackend.from_address(cast(self._backend.anya_jtag_backend, c_void_p).value)

        self.anya_strerror = self._backend.anya_strerror
        self.anya_strerror.restype = c_char_p
        self.anya_strerror.argtypes = [c_int]

        self.loaded = True

c_api = AnyaCAPI()

def c_api_load() -> AnyaCAPI:
    try:
        c_api.load()
        return c_api
    except AnyaBackendError as e:
        error(str(e))
        exit(-1)

def c_api_get() -> AnyaCAPI:
    return c_api
