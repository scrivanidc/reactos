#!/usr/bin/env python3
#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Make System32\caroots.bin, the root certificates crypt32
#              reads from the card, from boot/bootdata/caroots.inf
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# caroots.bin is the DER certificates one after the other (each DER
# SEQUENCE carries its own length). Only the roots below go in: those of
# the certificate authorities behind nearly all of the web's servers. Each
# program that opens the root store parses all of them, and crypt32 keeps
# a copy in the registry (HKLM\...\SystemCertificates\Root), so the full
# list (about 190 KB) would cost RAM in every program and in the hive.
# An empty KEEP list takes them all. The optional third file gets the same
# certificates as PEM (ca-bundle.crt: NetSurf hands it to libcurl, whose
# Schannel back end then checks the chain against them itself).
#
# Usage: mkcaroots.py <caroots.inf> <caroots.bin> [<ca-bundle.crt>]
#

import base64
import re
import struct
import sys

KEEP = {
    'Amazon Root CA 1', 'Amazon Root CA 2', 'Amazon Root CA 3', 'Amazon Root CA 4',
    'Certum Trusted Network CA',
    'COMODO RSA Certification Authority', 'COMODO ECC Certification Authority',
    'DigiCert Assured ID Root CA', 'DigiCert Global Root CA', 'DigiCert Global Root G2',
    'DigiCert Global Root G3', 'DigiCert High Assurance EV Root CA',
    'DigiCert Trusted Root G4', 'DigiCert TLS RSA4096 Root G5', 'DigiCert TLS ECC P384 Root G5',
    'Entrust Root Certification Authority', 'Entrust Root Certification Authority - G2',
    'GlobalSign Root CA - R3', 'GlobalSign Root CA - R6', 'GlobalSign ECC Root CA - R4',
    'GlobalSign ECC Root CA - R5', 'GlobalSign Root R46', 'GlobalSign Root E46',
    'Go Daddy Root Certificate Authority - G2', 'Starfield Root Certificate Authority - G2',
    'Starfield Services Root Certificate Authority - G2',
    'GTS Root R1', 'GTS Root R2', 'GTS Root R3', 'GTS Root R4',
    'IdenTrust Commercial Root CA 1',
    'ISRG Root X1', 'ISRG Root X2',
    'Microsoft RSA Root Certificate Authority 2017',
    'Microsoft ECC Root Certificate Authority 2017',
    'QuoVadis Root CA 2 G3',
    'Sectigo Public Server Authentication Root R46',
    'Sectigo Public Server Authentication Root E46',
    'SSL.com Root Certification Authority RSA', 'SSL.com Root Certification Authority ECC',
    'SSL.com TLS RSA Root CA 2022', 'SSL.com TLS ECC Root CA 2022',
    'USERTrust RSA Certification Authority', 'USERTrust ECC Certification Authority',
}

CERT_CERT_PROP_ID = 32


def main():
    text = open(sys.argv[1], encoding='utf-8').read().replace('\r\n', '\n')
    # Each certificate: a '; "<name>" (<size> bytes)' comment, then its
    # Blob value as hexadecimal bytes over continued lines
    entries = re.findall(r'^; "([^\n]*)" \(\d+ bytes\)\n(HKLM,.*?)(?=\n\s*\n|\n;|\Z)',
                         text, re.M | re.S)
    out = bytearray()
    pem = []
    names = set()
    for name, value in entries:
        name = name.strip()
        if KEEP and name not in KEEP:
            continue
        blob = bytes(int(h, 16) for h in re.findall(r'0x([0-9A-Fa-f]{2})\b', value.split('0x00000001', 1)[1]))
        # The registry blob: properties (id, 1, size, data); the
        # certificate is property 32
        offset = 0
        while offset + 12 <= len(blob):
            prop, reserved, size = struct.unpack_from('<III', blob, offset)
            if reserved != 1:
                sys.exit('%s: bad blob' % name)
            if prop == CERT_CERT_PROP_ID:
                der = blob[offset + 12:offset + 12 + size]
                if len(der) != size or der[0] != 0x30:
                    sys.exit('%s: bad certificate' % name)
                out += der
                text64 = base64.b64encode(der).decode('ascii')
                pem.append('# %s\n-----BEGIN CERTIFICATE-----\n%s\n-----END CERTIFICATE-----\n'
                           % (name, '\n'.join(text64[i:i + 64] for i in range(0, len(text64), 64))))
                names.add(name)
                break
            offset += 12 + size
        else:
            sys.exit('%s: no certificate' % name)
    missing = KEEP - names
    if missing:
        sys.exit('not in %s: %s' % (sys.argv[1], ', '.join(sorted(missing))))
    with open(sys.argv[2], 'wb') as f:
        f.write(out)
    if len(sys.argv) > 3:
        with open(sys.argv[3], 'w', newline='\n') as f:
            f.write('\n'.join(pem))


if __name__ == '__main__':
    main()
