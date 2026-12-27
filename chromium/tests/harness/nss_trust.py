#!/usr/bin/env python3
"""Trusts a test certificate authority in a scratch home folder only, with the
system's own libnss3 (BIRCH_TEST=clientcert, Linux). Run as its own process:
  nss_trust.py <scratch home> <ca.der>
Chromium reads ~/.pki/nssdb; the caller starts Aureo with HOME set to that
scratch folder, so the person's real certificates are never opened."""
import ctypes
import os
import sys


class Trust(ctypes.Structure):
    _fields_ = [("ssl", ctypes.c_uint), ("email", ctypes.c_uint), ("signing", ctypes.c_uint)]


def main(home, der_path):
    folder = os.path.join(os.path.abspath(home), ".pki", "nssdb")
    os.makedirs(folder, mode=0o700, exist_ok=True)
    with open(der_path, "rb") as f:
        der = f.read()
    nss, smime = ctypes.CDLL("libnss3.so"), ctypes.CDLL("libsmime3.so")
    if nss.NSS_InitReadWrite(("sql:" + folder).encode()) != 0:
        sys.exit("nss: no database")
    nss.PK11_GetInternalKeySlot.restype = ctypes.c_void_p
    slot = nss.PK11_GetInternalKeySlot()
    nss.PK11_InitPin.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
    nss.PK11_InitPin(slot, None, b"")
    smime.CERT_DecodeCertFromPackage.restype = ctypes.c_void_p
    cert = smime.CERT_DecodeCertFromPackage(der, len(der))
    nss.PK11_ImportCert.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ulong,
                                    ctypes.c_char_p, ctypes.c_int]
    if not cert or nss.PK11_ImportCert(slot, cert, 0, b"aureo-test", 0) != 0:
        sys.exit("nss: certificate not added")
    nss.CERT_GetDefaultCertDB.restype = ctypes.c_void_p
    nss.CERT_ChangeCertTrust.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(Trust)]
    trust = Trust((1 << 3) | (1 << 4), 0, 0)  # CERTDB_VALID_CA | CERTDB_TRUSTED_CA, websites only
    if nss.CERT_ChangeCertTrust(nss.CERT_GetDefaultCertDB(), cert, ctypes.byref(trust)) != 0:
        sys.exit("nss: certificate not trusted")
    nss.NSS_Shutdown()


if __name__ == "__main__":
    main(*sys.argv[1:3])
