#!/usr/bin/env python3
"""Decode and sanity-check a fight recording (rec.bin from the Amiga
fight recorder, src/platform/amiga/fight_recorder_amiga.c).

usage: analyze_rec.py rec.bin [--csv out.csv] [--marks rec_marks.txt]

Prints a compact timeline and a list of frames where the numbers do not
add up: position steps that disagree with velocity, airborne fighters with
no gravity, runaway coordinates, animation cursors that stop, the camera
drifting away from the fighters, and dispatch spikes.
"""
import argparse
import collections
import struct
import sys

NODE = 256
ENT = 64
FIX = 65536.0


def s32(v):
    return v - (1 << 32) if v & 0x80000000 else v


def layout(magic):
    cam = 128 if magic >= 0x4d4b5232 else 0
    v3 = magic >= 0x4d4b5233
    size = 16 + NODE * 2 + ENT * 2 + 32 + 64 + cam + 4 + 96 * 4
    if v3:
        size += 96 * 4 + 2 * (8 + 512)
    if magic >= 0x4d4b5234:
        size += 36
    if magic >= 0x4d4b5235:
        size += 4 + 128 + 16
    if magic >= 0x4d4b5236:
        size += 96 * 8 + 8 + 8 * (40 if magic >= 0x4d4b5237 else 16)
    if magic >= 0x4d4b5238:
        size += 4 + 16 * 24
    return size, cam


def words(b):
    return struct.unpack('>%dI' % (len(b) // 4), b)


def decode(path):
    data = open(path, 'rb').read()
    magic = struct.unpack_from('>I', data, 0)[0]
    size, cam = layout(magic)
    out = []
    for off in range(0, len(data) - size + 1, size):
        r = data[off:off + size]
        m, frame, p1, p2 = struct.unpack_from('>4I', r, 0)
        if m != magic:
            break
        o = 16
        n1, n2 = words(r[o:o + NODE]), words(r[o + NODE:o + 2 * NODE]); o += 2 * NODE
        e1, e2 = words(r[o:o + ENT]), words(r[o + ENT:o + 2 * ENT]); o += 2 * ENT
        inp = r[o:o + 32]; o += 32
        glob = words(r[o:o + 64]); o += 64
        camw = words(r[o:o + cam]) if cam else (); o += cam
        nd = struct.unpack_from('>I', r, o)[0]; o += 4
        nlist = 192 if magic >= 0x4d4b5236 else 96
        disp = words(r[o:o + nlist * 4])[:min(nd, nlist)]; o += nlist * 4
        dnode, watch = (), []
        if magic >= 0x4d4b5233:
            dnode = words(r[o:o + nlist * 4])[:min(nd, nlist)]; o += nlist * 4
            for _ in range(2):
                wva, wnode = struct.unpack_from('>2I', r, o)
                watch.append(dict(va=wva, node=wnode, n=words(r[o + 8:o + 264]),
                                  grp=words(r[o + 264:o + 520])))
                o += 520
        mstack = ()
        if magic >= 0x4d4b5234:
            mstack = words(r[o:o + 36]); o += 36
        rcam = None
        if magic >= 0x4d4b5235:
            cn = words(r[o:o + 148]); o += 148
            rcam = dict(idx=cn[0], cb=cn[1 + 2], ang=[s32(v) for v in cn[1 + 6:1 + 9]],
                        pos=[s32(v) / FIX for v in cn[1 + 0x15:1 + 0x18]],
                        vel=[s32(v) / FIX for v in cn[1 + 0x1b:1 + 0x1e]],
                        view=[s32(v) / FIX for v in cn[33:36]])
        total, misses = nd, []
        if magic >= 0x4d4b5236:
            total, nmiss = struct.unpack_from('>2I', r, o); o += 8
            mw = 40 if magic >= 0x4d4b5237 else 16
            for k in range(8):
                m4 = words(r[o:o + mw]); o += mw
                if k < nmiss:
                    misses.append(dict(va=m4[0] & 0x7fffffff, sel=m4[1], ent=m4[2], cur=m4[3],
                                       track=m4[4:5], cursor=m4[5:6], around=m4[6:10]))
        camv = []
        if magic >= 0x4d4b5238:
            ncw = struct.unpack_from('>I', r, o)[0]; o += 4
            for k in range(16):
                c6 = words(r[o:o + 24]); o += 24
                if k < ncw:
                    camv.append(dict(va=c6[0], sel=c6[1], x0=s32(c6[2]) / FIX, x1=s32(c6[3]) / FIX,
                                     z0=s32(c6[4]) / FIX, z1=s32(c6[5]) / FIX))
        out.append(dict(camv=camv, total=total, misses=misses, rcam=rcam, mstack=mstack, frame=frame, p=(p1, p2), n=(n1, n2), e=(e1, e2),
                        inp=inp, g=glob, cam=camw, nd=nd, disp=disp,
                        dnode=dnode, watch=watch))
    return out


def fighter(n):
    w = lambda o: s32(n[o // 4]) / FIX
    return dict(x=w(0x54), y=w(0x58), z=w(0x5c), vx=w(0x6c), vy=w(0x70),
                vz=w(0x74), spin=w(0x78), grav=w(0x4c), ground=w(0x48),
                st=n[0x34 // 4], cb=n[8 // 4], ent=n[0x28 // 4])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('rec')
    ap.add_argument('--csv')
    ap.add_argument('--marks')
    ap.add_argument('--every', type=int, default=10)
    a = ap.parse_args()
    recs = decode(a.rec)
    if not recs:
        sys.exit('no records')
    print('%d records, frames %d..%d' % (len(recs), recs[0]['frame'], recs[-1]['frame']))
    if a.marks:
        print('input marks (s since fight start):', open(a.marks).read().replace('\n', '; '))

    rows, issues = [], collections.defaultdict(list)
    prev = None
    disp_count = collections.Counter()
    for r in recs:
        f = [fighter(r['n'][0]), fighter(r['n'][1])]
        cam = [s32(v) / FIX for v in r['cam'][6:18]] if r['cam'] else []
        rows.append((r, f, cam))
        disp_count.update(r['disp'])
        if r['nd'] >= (192 if r['total'] != r['nd'] else 90):
            issues['dispatch list full (handlers lost)'].append(r['frame'])
        for m in r['misses']:
            issues['unresolved VA %06x' % m['va']].append(r['frame'])
        for i, x in enumerate(f):
            tag = 'P%d' % (i + 1)
            if abs(x['x']) > 60 or x['y'] < -40 or x['y'] > 5:
                issues[tag + ' position out of arena'].append(r['frame'])
            if x['y'] < -2.0 and x['grav'] == 0 and abs(x['vy']) > 0:
                issues[tag + ' airborne with zero gravity (+0x4c)'].append(r['frame'])
            if prev is not None and r['frame'] == prev[0]['frame'] + 1:
                px = prev[1][i]
                dy, dx = x['y'] - px['y'], x['x'] - px['x']
                if abs(dy - px['vy']) > 0.02 and abs(dy - x['vy']) > 0.02 and abs(dy) > 0.02:
                    issues[tag + ' y step != vy'].append(r['frame'])
                if abs(dx) > 1.0:
                    issues[tag + ' x jump > 1.0 in one frame'].append(r['frame'])
        prev = (r, f, cam)

    # animation: cursor (+8) and countdown (+0xc) of each fighter's entity
    for i in range(2):
        stuck, last, run = [], None, 0
        for r, f, c in rows:
            cur = (r['e'][i][1], r['e'][i][2], r['e'][i][3])
            run = run + 1 if cur == last else 0
            if run == 120:
                stuck.append(r['frame'])
            last = cur
        if stuck:
            issues['P%d anim entity frozen 120 frames' % (i + 1)] = stuck

    print('\n-- timeline (every %d frames) --' % a.every)
    print('frame   P1 x     y     vy   grav  st      cb     |  P2 x     y     vy   grav  st      cb     | nd  cam[0..5]')
    for k, (r, f, cam) in enumerate(rows):
        if k % a.every:
            continue
        p = ['%6.2f %6.2f %5.2f %5.2f %05x %06x' % (x['x'], x['y'], x['vy'], x['grav'],
                                                    x['st'] & 0xfffff, x['cb'] & 0xffffff) for x in f]
        print('%6d  %s | %s | %3d %s' % (r['frame'], p[0], p[1], r['nd'],
                                        ' '.join('%7.2f' % v for v in cam[:6])))
    if rows and rows[0][0].get('watch'):
        print('\n-- watched nodes (group +0x6c pos, +0x78 ang) vs fighter midpoint --')
        for k, (r, f, cam) in enumerate(rows):
            if k % a.every:
                continue
            mid = (f[0]['x'] + f[1]['x']) / 2
            parts = []
            for w in r['watch']:
                g = w['grp']
                v = lambda o: s32(g[o // 4]) / FIX if g else 0.0
                parts.append('%06x n%06x pos %7.2f %7.2f %7.2f ang %7.2f %7.2f %7.2f' % (
                    w['va'], w['node'], v(0x6c), v(0x70), v(0x74), v(0x78), v(0x7c), v(0x80)))
            print('%6d mid %6.2f | %s' % (r['frame'], mid, ' | '.join(parts)))

    if rows and rows[0][0].get('rcam'):
        print('\n-- render camera (node at 0x52ab10: +0x54 pos, +0x18 angles) vs fighters --')
        for k, (r, f, cam) in enumerate(rows):
            if k % a.every:
                continue
            c = r['rcam']
            print('%6d n%06x cb%06x pos %7.2f %7.2f %7.2f ang %6d %6d %6d | P1x %6.2f P2x %6.2f mid %6.2f' % (
                r['frame'], c['idx'] * 4, c['cb'] & 0xffffff, c['pos'][0], c['pos'][1], c['pos'][2],
                c['ang'][0], c['ang'][1], c['ang'][2], f[0]['x'], f[1]['x'], (f[0]['x'] + f[1]['x']) / 2))

    camv = collections.defaultdict(lambda: [0, 0.0])
    for r, f, cam in rows:
        for c in r.get('camv', ()):
            k = (c['va'], c['sel'] * 4)
            camv[k][0] += 1
            camv[k][1] += abs(c['x1'] - c['x0'])
    if camv:
        print('\n-- camera velocity +0x6c changes, charged to the dispatch before them --')
        for (va, node), (n, tot) in sorted(camv.items(), key=lambda kv: -kv[1][0]):
            print('  %06x on node %06x: %d changes, sum |dvx| %.2f' % (va, node, n, tot))

    print('\n-- issues --')
    if not issues:
        print('none')
    for k, v in sorted(issues.items()):
        print('%-45s %5d frames, first %s' % (k, len(v), v[:6]))
    print('\n-- most dispatched VAs --')
    for va, n in disp_count.most_common(25):
        print('  %08x %d' % (va, n))
    if a.csv:
        with open(a.csv, 'w') as fo:
            fo.write('frame,p1x,p1y,p1z,p1vx,p1vy,p1st,p2x,p2y,p2z,p2vx,p2vy,p2st,nd\n')
            for r, f, cam in rows:
                fo.write('%d,%s,%s,%d\n' % (r['frame'], ','.join(
                    '%.4f' % f[0][k] for k in ('x', 'y', 'z', 'vx', 'vy')) + ',%d' % f[0]['st'],
                    ','.join('%.4f' % f[1][k] for k in ('x', 'y', 'z', 'vx', 'vy')) + ',%d' % f[1]['st'],
                    r['nd']))


if __name__ == '__main__':
    main()
