# What each boss brain does, situation by situation, from off-screen duel logs (duel_offscreen_eval.py).
# python duel_behavior_report.py label=log [label=log ...] [--json=out.json]
# A log is one brain against one autopilot style. Everything is read from the boss's own log lines:
#   DuelBoss kind=0/1/2 (opening / defense / chain decisions, with band and the player's phase),
#   DuelMetric window (each blow's outcome), mix / mix bite / mix punish, brainstats (running totals), DuelResult.
import re, sys, json, collections

PHASES = {0: 'idle', 1: 'idle far', 4: 'guarding', 5: 'winding up', 6: 'swinging', 7: 'recovering', 9: 'groggy'}
BANDS = ['close', 'mid', 'far', 'very far']
OUT = ['hit', 'parried', 'guarded', 'dodged', 'cut', 'whiff']


def kind_of(action):
    if action >= 5: return 'attack'
    return {0: 'wait', 1: 'approach', 2: 'back off', 3: 'strafe', 4: 'strafe'}[action]


def read(path):
    L = open(path, encoding='utf-8', errors='ignore').read().splitlines()
    r = dict(rounds=[], open=collections.Counter(), openPhase=collections.defaultdict(collections.Counter),
             openBand=collections.defaultdict(collections.Counter), attacks=collections.Counter(),
             defense=collections.Counter(), chain=collections.Counter(),
             bossOut=collections.Counter(), playerOut=collections.Counter(),
             phaseOut=collections.defaultdict(collections.Counter), attackOut=collections.defaultdict(collections.Counter),
             mixed=0, mixAll=0, mixKinds=collections.Counter(), bites=0, punish=0, mixOut=collections.Counter(), normalOut=collections.Counter(), blows=0)
    ctx = None; mixNext = None; last = None
    for l in L:
        if 'DuelBoss kind=0 action=' in l:
            m = re.search(r'action=(\d+) \(opening: ([^)]*?)\s*(?:\(catching breath)?\) band=(\d) cue=(\d) phase=(\d+)', l)
            if not m: continue
            a, name, band, phase = int(m[1]), m[2].strip(), int(m[3]), int(m[5])
            k = kind_of(a); r['open'][k] += 1
            r['openPhase'][phase][k] += 1; r['openBand'][band][k] += 1
            if k == 'attack': r['attacks'][name] += 1; ctx = (phase, band, name)
            else: ctx = None
        elif 'DuelBoss kind=1 action=' in l:
            m = re.search(r'\(defense: ([^)]*)\)', l)
            if m: r['defense'][m[1].replace(' / parry', '').replace('back dodge', 'dodge').replace('left dodge', 'dodge').replace('right dodge', 'dodge')] += 1
        elif 'DuelBoss kind=2 action=' in l:
            m = re.search(r'\(chain \d+: ([^)]*)\)', l)
            if m: r['chain']['keep' if m[1] == 'keep combo' else 'cut'] += 1
        elif 'DuelMetric mix attack=' in l:
            mk = re.search(r'kind=(\w+)', l); mk = mk[1] if mk else 'normal'
            r['mixAll'] += 1; r['mixKinds'][mk] += 1
            if mk != 'normal': r['mixed'] += 1
            mixNext = mk
        elif 'DuelMetric mix bite' in l: r['bites'] += 1
        elif 'DuelMetric mix punish' in l: r['punish'] += 1
        elif 'DuelMetric window who=' in l:
            m = re.search(r'who=(\w+) attack=(\S+) idx=\d+ outcome=(\w+)', l)
            if not m: continue
            who, att, o = m[1], m[2].replace('AM_Boss_', '').replace('AM_', ''), m[3]
            if who == 'boss':
                r['bossOut'][o] += 1; r['attackOut'][att][o] += 1
                if ctx: r['phaseOut'][ctx[0]][o] += 1
                if mixNext: (r['normalOut'] if mixNext == 'normal' else r['mixOut'])[o] += 1; mixNext = None
            else: r['playerOut'][o] += 1
        elif 'brainstats brain=' in l:
            d = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', l.split('brainstats', 1)[1])}
            prev = last or {}
            r['rounds'].append({k: d[k] - prev.get(k, 0) for k in d})
            r['brain'] = re.search(r'brain=(\S+)', l)[1]; last = d
    return r


def pct(a, b): return 100.0 * a / b if b else 0.0


def summary(r):
    R = r['rounds']; n = len(R)
    ph = [x['playerhits'] for x in R]
    third = max(1, n // 3)
    b = r['bossOut']; nb = sum(b.values()); p = r['playerOut']; npl = sum(p.values())
    at = r['attacks']; na = sum(at.values()); top2 = sum(v for _, v in at.most_common(2))
    s = dict(brain=r.get('brain'), rounds=n, wins=sum(x['bosswins'] for x in R),
             playerhits=sum(ph) / max(1, n), first=sum(ph[:third]) / third, last=sum(ph[-third:]) / third,
             bossblows=nb / max(1, n), **{'boss_' + o: pct(b[o], nb) for o in OUT},
             playerblows=npl / max(1, n), **{'def_' + o: pct(p[o], npl) for o in OUT},
             kinds=len(at), top2=pct(top2, na), mixed=pct(r['mixed'], r['mixAll']), bite=pct(r['bites'], r['mixed']),
             mixhit=pct(r['mixOut']['hit'], sum(r['mixOut'].values())), normalhit=pct(r['normalOut']['hit'], sum(r['normalOut'].values())),
             mixKinds={k: pct(v, r['mixAll']) for k, v in r['mixKinds'].items()},
             open={k: pct(v, sum(r['open'].values())) for k, v in r['open'].items()},
             defense={k: pct(v, sum(r['defense'].values())) for k, v in r['defense'].items()},
             chainkeep=pct(r['chain']['keep'], sum(r['chain'].values())),
             phaseAttack={PHASES.get(ph_, str(ph_)): (pct(c['attack'], sum(c.values())), sum(c.values())) for ph_, c in sorted(r['openPhase'].items())},
             phaseHit={PHASES.get(ph_, str(ph_)): (pct(c['hit'], sum(c.values())), sum(c.values())) for ph_, c in sorted(r['phaseOut'].items())},
             bandAttack={BANDS[b_]: (pct(c['attack'], sum(c.values())), sum(c.values())) for b_, c in sorted(r['openBand'].items())},
             topAttacks=[(k, pct(v, na)) for k, v in at.most_common(4)],
             curve=ph)
    return s


if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    out = {}
    for a in args:
        label, path = a.split('=', 1)
        out[label] = summary(read(path))
    rows = [('rounds', 'rounds', '{:.0f}'), ('boss wins', 'wins', '{:.0f}'), ('player hits / round', 'playerhits', '{:.2f}'),
            ('  first third', 'first', '{:.2f}'), ('  last third', 'last', '{:.2f}'), ('boss blows / round', 'bossblows', '{:.1f}')] + \
           [('boss blow ' + o + ' %', 'boss_' + o, '{:.0f}') for o in OUT] + [('player blows / round', 'playerblows', '{:.1f}')] + \
           [('player blow ' + o + ' %', 'def_' + o, '{:.0f}') for o in OUT] + \
           [('attack kinds', 'kinds', '{:.0f}'), ('top two %', 'top2', '{:.0f}'), ('mixed %', 'mixed', '{:.0f}'),
            ('mix bitten %', 'bite', '{:.0f}'), ('mixed blow hit %', 'mixhit', '{:.0f}'), ('plain blow hit %', 'normalhit', '{:.0f}'), ('chain keep %', 'chainkeep', '{:.0f}')]
    L = list(out)
    print('| | ' + ' | '.join(L) + ' |'); print('|---' * (len(L) + 1) + '|')
    for name, k, f in rows: print(f'| {name} | ' + ' | '.join(f.format(out[x][k]) for x in L) + ' |')
    for key, title in (('open', 'opening choice %'), ('defense', 'defense choice %')):
        ks = sorted({k for x in L for k in out[x][key]})
        for k in ks: print(f'| {title}: {k} | ' + ' | '.join(f"{out[x][key].get(k, 0):.0f}" for x in L) + ' |')
    for key, title in (('phaseAttack', 'attacks when player is'), ('phaseHit', 'hit % of attacks started when player is'), ('bandAttack', 'attacks at band')):
        ks = []
        for x in L:
            for k in out[x][key]:
                if k not in ks: ks.append(k)
        for k in ks: print(f'| {title} {k} | ' + ' | '.join((lambda v: f'{v[0]:.0f} ({v[1]})' if v else '-')(out[x][key].get(k)) for x in L) + ' |')
    for x in L: print(x, 'top attacks', ', '.join(f'{k} {v:.0f}%' for k, v in out[x]['topAttacks']), '| curve', out[x]['curve'])
    j = [a for a in sys.argv if a.startswith('--json')]
    if j: json.dump(out, open(j[0].split('=', 1)[1], 'w'), indent=1)
