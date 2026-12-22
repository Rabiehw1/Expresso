#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Espresso contributors
# SPDX-License-Identifier: MPL-2.0
"""Checks that none of the keys removed from Cemu appears anywhere in this repository's Git history.

The values are read from an upstream Cemu checkout at the imported commit, so this file holds none of
them, and only locations are printed, never values.

    python3 tools/check_no_keys.py <cemu-checkout>            every object in .git (all history)
    python3 tools/check_no_keys.py <cemu-checkout> <folder>   files in a folder
"""
import re, sys, os
up = sys.argv[1]
def arr(path, name):
    t = open(os.path.join(up, path)).read()
    m = re.search(re.escape(name) + r'(?:\[[^\]]*\]|\s*=)?\s*=?\s*\{([^}]*)\}', t)
    return bytes(int(x, 16) for x in re.findall(r'0x([0-9A-Fa-f]{2})', m.group(1)))
keys = {}
keys['common'] = arr('src/Cemu/ncrypto/ncrypto.cpp', 'commonKey[16]')
ik = arr('src/Cafe/OS/libs/nn_idbe/nn_idbe.cpp', 'idbeAesKeys[4 * 16]')
for i in range(4): keys[f'idbe{i}'] = ik[16*i:16*i+16]
keys['idbe_iv'] = arr('src/Cafe/OS/libs/nn_idbe/nn_idbe.cpp', 'idbeAesIv[16]')
keys['boss_aes'] = arr('src/Cafe/IOSU/nn/boss/boss_service.cpp', 'bossAesKey[16]')
t = open(os.path.join(up, 'src/Cafe/IOSU/nn/boss/boss_service.cpp')).read()
keys['boss_hmac'] = re.search(r'HMAC\(EVP_sha256\(\), "([A-Za-z0-9]{64})"', t).group(1).encode()
for n in ['dataKey_hmacKey[16]','dataKey_xorPad[32]','tagKey_hmacKey[16]','tagKey_magicBytes[16]','tagKey_xorPad[32]','dataKey_magicBytes[14]']:
    keys['amiibo_'+n.split('[')[0]] = arr('src/Cafe/OS/libs/nn_nfp/AmiiboCrypto.h', n)
for n in ['sNfcKey[]','sNfcKeyIV[]']:
    keys['nfc_'+n[:-2]] = arr('src/Cafe/IOSU/ccr_nfc/iosu_ccr_nfc.cpp', n)
t = open(os.path.join(up, 'src/Cemu/napi/napi_act.cpp')).read()
for m in re.finditer(r'"X-Nintendo-Client-(ID|Secret)", "([0-9a-fA-F]{32})"', t): keys['act_'+m.group(1)] = m.group(2).encode()
t = open(os.path.join(up, 'src/Cafe/OS/libs/nn_olv/nn_olv_Common.h')).read()
keys['olv'] = re.search(r'OLV_CLIENT_ID "([0-9a-fA-F]{32})"', t).group(1).encode()
t = open(os.path.join(up, 'src/Cafe/OS/libs/nn_act/nn_act.cpp')).read()
keys['eshop'] = re.search(r'pEcServiceToken\.GetPtr\(\), "([0-9a-fA-F]{32})"', t).group(1).encode()
keys['infinity'] = arr('src/Cafe/OS/libs/nsyshid/Infinity.cpp', 'SHA1_CONSTANT')
for n in ['COMMAND_KEY','CHAR_CONSTANT','PWD_CONSTANT']:
    keys['dim_'+n] = arr('src/Cafe/OS/libs/nsyshid/Dimensions.cpp', n)
textual = {'boss_hmac','act_ID','act_Secret','olv','eshop'}
patterns = {}
for k, v in keys.items():
    assert len(v) >= 14, (k, len(v))
    if k in textual:
        patterns[k] = [re.compile(re.escape(v.decode()), re.I)]
    else:
        h = v.hex()
        sep = r'(?:[\s,]*0x|[\s,:\-]*)'
        byte_pat = sep.join(h[i:i+2] for i in range(0, len(h), 2))
        patterns[k] = [re.compile(byte_pat, re.I)]
print(f'{len(keys)} removed values loaded', file=sys.stderr)
def check_text(label, text):
    flat = re.sub(r'\s+', '', text)
    hits = []
    for k, pats in patterns.items():
        for p in pats:
            if p.search(text) or p.search(flat):
                hits.append(k)
    if hits:
        print(f'HIT {label}: {sorted(set(hits))}')
    return bool(hits)
def check_bin(label, data):
    hits = [k for k, v in keys.items() if v in data]
    if hits: print(f'HIT(bin) {label}: {sorted(hits)}')
    return bool(hits)
found = False
target = sys.argv[2] if len(sys.argv) > 2 else None
if target is None:
    import subprocess
    # every blob in the object database, reachable or not
    proc = subprocess.Popen(['git', 'cat-file', '--batch-all-objects', '--batch'], stdout=subprocess.PIPE)
    count = 0
    while True:
        header = proc.stdout.readline()
        if not header:
            break
        sha, kind, size = header.decode().split()
        data = proc.stdout.read(int(size))
        proc.stdout.read(1)
        count += 1
        if kind in ('blob', 'commit', 'tag'):
            found |= check_bin(f'{kind} {sha}', data)
            found |= check_text(f'{kind} {sha}', data.decode('utf-8', 'replace'))
    print(f'{count} objects searched', file=sys.stderr)
elif target == '-':
    data = sys.stdin.buffer.read()
    found |= check_bin('stdin', data)
    found |= check_text('stdin', data.decode('utf-8', 'replace'))
else:
    for dp, dn, fn in os.walk(target):
        dn[:] = [d for d in dn if d != '.git']
        for f in fn:
            p = os.path.join(dp, f)
            try: data = open(p, 'rb').read()
            except Exception: continue
            found |= check_bin(p, data)
            if b'\0' not in data[:4096]:
                found |= check_text(p, data.decode('utf-8', 'replace'))
print('Nintendo keys found' if found else 'No removed key found')
sys.exit(1 if found else 0)
