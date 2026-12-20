"""Minimal standard NRO for disposable package tests."""
import struct

def fake(version):
    end=0x62000
    image=bytearray(end+56+128+0x4000)
    struct.pack_into('<I',image,4,0xf0)
    image[0xf0:0xf4]=b'MOD0'
    struct.pack_into('<4s9I',image,16,b'NRO0',0,end,0,0,0x1000,0x1000,0x1000,0x2000,end-0x2000)
    struct.pack_into('<4sI6Q',image,end,b'ASET',0,56,128,184,0x4000,0,0)
    p=end+184
    image[p:p+10]=b'NX2 BreRun'
    image[p+512:p+518]=b'IZMYSH'
    image[p+0x3060:p+0x3060+len(version)]=version.encode()
    return bytes(image)
