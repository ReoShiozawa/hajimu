"""はじむの共有ライブラリを既存のPythonプロセスから呼び出す。信頼済みのコード専用。"""
import ctypes
import json
from pathlib import Path


class HajimuError(Exception):
    def __init__(self, diagnostics):
        self.diagnostics = diagnostics
        super().__init__("\n".join(item["message"] for item in diagnostics) or "Hajimu failed")


class Runtime:
    def __init__(self, library):
        lib = ctypes.CDLL(str(Path(library).resolve(strict=True)))
        lib.hajimu_embed_abi_version.restype = ctypes.c_uint
        if lib.hajimu_embed_abi_version() != 1:
            raise RuntimeError("Unsupported Hajimu embedding ABI")
        lib.hajimu_embed_run_json.argtypes = [ctypes.c_char_p] * 3
        lib.hajimu_embed_analyze.argtypes = [ctypes.c_char_p] * 2
        # c_char_pの自動変換では解放すべき元ポインタを失う。
        lib.hajimu_embed_run_json.restype = ctypes.c_void_p
        lib.hajimu_embed_analyze.restype = ctypes.c_void_p
        lib.hajimu_embed_free.argtypes = [ctypes.c_void_p]
        lib.hajimu_embed_free.restype = None
        self.lib = lib

    def _call(self, function, *args):
        if any("\0" in arg for arg in args):
            raise ValueError("NUL is not supported in source or file names")
        ptr = function(*(arg.encode("utf-8") for arg in args))
        if not ptr:
            raise RuntimeError("Hajimu runtime busy or result unavailable")
        try:
            return json.loads(ctypes.string_at(ptr))
        finally:
            self.lib.hajimu_embed_free(ptr)

    def analyze(self, source, filename="<python>"):
        return self._call(self.lib.hajimu_embed_analyze, source, filename)

    def run(self, source, data=None, filename="<python>"):
        payload = json.dumps(data, ensure_ascii=False, allow_nan=False)
        result = self._call(self.lib.hajimu_embed_run_json, source, filename, payload)
        if not result["ok"]:
            raise HajimuError(result["diagnostics"])
        return result["value"]
