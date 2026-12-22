import ctypes as c
import json
import os
from pathlib import Path
import sqlite3
import sys
import tempfile

Ptr = c.c_void_p


def library(path):
    lib = c.CDLL(path)
    lib.hasu_open.argtypes = [c.c_char_p, c.POINTER(Ptr), Ptr]
    lib.hasu_call.argtypes = [Ptr, c.c_char_p, c.c_char_p, Ptr, Ptr, c.POINTER(Ptr), Ptr]
    lib.hasu_free.argtypes = lib.hasu_close.argtypes = [Ptr]
    lib.hasu_free.restype = lib.hasu_close.restype = None
    assert lib.hasu_abi_version() == 1
    return lib


class Handle:
    def __init__(self, lib, path):
        self.lib = lib
        self.ptr = Ptr()
        status = lib.hasu_open(os.fsencode(path), c.byref(self.ptr), None)
        if status:
            raise RuntimeError("open", path, status)

    def __enter__(self):
        return self

    def __exit__(self, *args):
        self.lib.hasu_close(self.ptr)

    def __call__(self, op, **request):
        data = json.dumps(request, ensure_ascii=False).encode()
        response = Ptr()
        status = self.lib.hasu_call(self.ptr, op.encode(), data, None, None, c.byref(response), None)
        if status:
            raise RuntimeError(op, status)
        try:
            return json.loads(c.string_at(response))
        finally:
            self.lib.hasu_free(response)

    def cancel(self, op, request, at_final=True):
        @c.CFUNCTYPE(c.c_int32, Ptr, c.c_uint64, c.c_uint64)
        def callback(_, done, total):
            return int(not at_final or (total > 0 and done == total))

        response = Ptr()
        status = self.lib.hasu_call(self.ptr, op.encode(), json.dumps(request).encode(),
                                    callback, None, c.byref(response), None)
        assert status == 3 and not response.value
