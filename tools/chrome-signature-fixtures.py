#!/usr/bin/env python3
"""Generate harmless, locally signed CRX fixtures; never contacts the store."""
import hashlib
import io
import json
from pathlib import Path
import struct
import subprocess
import sys
import zipfile

root = Path(sys.argv[1])
root.mkdir(parents=True, exist_ok=True)

def run(*args):
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

def field(tag, value):
    def varint(n):
        out = bytearray()
        while n > 127:
            out.append((n & 127) | 128)
            n >>= 7
        return bytes(out) + bytes([n])
    return varint(tag * 8 + 2) + varint(len(value)) + value

def archive(version):
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w') as z:
        z.writestr('manifest.json', json.dumps({'manifest_version': 3, 'name': 'Signature fixture', 'version': version}))
    return out.getvalue()

cases = []
for kind in ['rsa', 'ec']:
    key = root / (kind + '.pem')
    if kind == 'rsa':
        run('openssl', 'genrsa', '-out', str(key), '2048')
    else:
        run('openssl', 'ecparam', '-name', 'prime256v1', '-genkey', '-noout', '-out', str(key))
    pub = root / (kind + '.der')
    run('openssl', 'pkey', '-in', str(key), '-pubout', '-outform', 'DER', '-out', str(pub))
    public = pub.read_bytes()
    digest = hashlib.sha256(public).digest()[:16]
    extid = ''.join(chr(97 + n) for b in digest for n in [b >> 4, b & 15])
    (root / (kind + '.id')).write_text(extid)
    def sign(message, sha='sha256'):
        (root / 'message').write_bytes(message)
        run('openssl', 'dgst', '-' + sha, '-sign', str(key), '-out', str(root / 'signature'), str(root / 'message'))
        return (root / 'signature').read_bytes()
    signed = field(1, digest)
    payload = archive('2.0')
    message = b'CRX3 SignedData\0' + struct.pack('<I', len(signed)) + signed + payload
    proof = field(1, public) + field(2, sign(message))
    header = field(2 if kind == 'rsa' else 3, proof) + field(10000, signed)
    good = b'Cr24' + struct.pack('<II', 3, len(header)) + header + payload
    def case(name, data, accept=False, requested=extid):
        name = kind + '-' + name
        (root / (name + '.crx')).write_bytes(data)
        cases.append({'name': name, 'id': requested, 'accept': accept})
    case('valid', good, True)
    case('changed-archive', good[:-1] + bytes([good[-1] ^ 1]))
    case('wrong-publisher', good, requested='a' * 32)
    changed = bytearray(good)
    changed[12 + len(header) - 1] ^= 1
    case('changed-id', changed)
    case('unsigned', b'Cr24' + struct.pack('<II', 3, 0) + payload)
    no_proof = field(10000, signed)
    case('no-proof', b'Cr24' + struct.pack('<II', 3, len(no_proof)) + no_proof + payload)
    forged_signed = field(1, bytes(16))
    forged_message = b'CRX3 SignedData\0' + struct.pack('<I', len(forged_signed)) + forged_signed + payload
    forged_proof = field(1, public) + field(2, sign(forged_message))
    forged_header = field(2 if kind == 'rsa' else 3, forged_proof) + field(10000, forged_signed)
    case('valid-signature-wrong-key', b'Cr24' + struct.pack('<II', 3, len(forged_header)) + forged_header + payload, requested='a' * 32)
    bad_signature = field(1, public) + field(2, bytes(64 if kind == 'ec' else 256))
    bad_header = field(2 if kind == 'rsa' else 3, bad_signature) + field(10000, signed)
    case('invalid-signature', b'Cr24' + struct.pack('<II', 3, len(bad_header)) + bad_header + payload)

    case('unsupported', good[:4] + struct.pack('<I', 4) + good[8:])
    case('oversized', good[:8] + struct.pack('<I', 0xffffffff) + good[12:])
    case('duplicate-signed', b'Cr24' + struct.pack('<II', 3, len(header + field(10000, signed))) + header + field(10000, signed) + payload)
    for length in [0, 4, 8, 12, 15, 30]:
        case('truncated-' + str(length), good[:length])
    if kind == 'rsa':
        sig = sign(payload, 'sha1')
        legacy = b'Cr24' + struct.pack('<III', 2, len(public), len(sig)) + public + sig + payload
        case('crx2-valid', legacy, True)
        case('crx2-tampered', legacy[:-1] + bytes([legacy[-1] ^ 1]))
        case('crx2-wrong-publisher', legacy, requested='a' * 32)
# As the store packs them: an older 1024-bit publisher key, the store's own EC co-signature, and a field Aureo skips.
old = root / 'old.pem'
run('openssl', 'genrsa', '-out', str(old), '1024')
def public_of(key):
    run('openssl', 'pkey', '-in', str(key), '-pubout', '-outform', 'DER', '-out', str(root / 'public'))
    return (root / 'public').read_bytes()
def signature_of(key, message):
    (root / 'message').write_bytes(message)
    run('openssl', 'dgst', '-sha256', '-sign', str(key), '-out', str(root / 'signature'), str(root / 'message'))
    return (root / 'signature').read_bytes()
payload = archive('2.0')
digest = hashlib.sha256(public_of(old)).digest()[:16]
signed = field(1, digest)
message = b'CRX3 SignedData\0' + struct.pack('<I', len(signed)) + signed + payload
ec = root / 'ec.pem'
store_proof = field(3, field(1, public_of(ec)) + field(2, signature_of(ec, message)))
own_proof = field(2, field(1, public_of(old)) + field(2, signature_of(old, message)))
extid = ''.join(chr(97 + n) for b in digest for n in [b >> 4, b & 15])
for name, proofs, accept in [('store-shape', own_proof + store_proof, True), ('store-signature-only', store_proof, False)]:
    header = proofs + field(4, b'verified contents') + field(10000, signed)
    (root / (name + '.crx')).write_bytes(b'Cr24' + struct.pack('<II', 3, len(header)) + header + payload)
    cases.append({'name': name, 'id': extid, 'accept': accept})
(root / 'cases.json').write_text(json.dumps(cases))
# Seed a legitimate installed copy and a local update source for end-to-end tests.
profile = root / 'profile'
for kind in ['rsa', 'ec']:
    extid = (root / (kind + '.id')).read_text()
    live = profile / 'Extensions' / ('chrome-' + extid)
    live.mkdir(parents=True)
    with zipfile.ZipFile(io.BytesIO(archive('1.0'))) as z:
        z.extractall(live)
    source = root / 'updates'
    source.mkdir(exist_ok=True)
    (source / (extid + '.crx')).write_bytes((root / (kind + '-valid.crx')).read_bytes())
