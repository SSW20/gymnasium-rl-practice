# Is the difference between two bosses chance? Label-shuffle test on the player's hits per round, style by style.
# python duel_behavior_test.py <tag> brainA brainB [...]   (reads Saved/Logs/off_<tag>_<brain>_<style>.log)
import sys, random, re, statistics as st
from duel_behavior_report import read
tag, brains = sys.argv[1], sys.argv[2:]
L = 'E:/EL/RL_UNREAL/Saved/Logs/off_%s_%s_%d.log'
random.seed(1)
D = {(b, s): [x['playerhits'] for x in read(L % (tag, b, s))['rounds']] for b in brains for s in range(3)}
W = {(b, s): [x['bosswins'] for x in read(L % (tag, b, s))['rounds']] for b in brains for s in range(3)}
def p(a, b, n=20000):
    d = abs(st.mean(a) - st.mean(b)); z = a + b; k = 0
    for _ in range(n): random.shuffle(z); k += abs(st.mean(z[:len(a)]) - st.mean(z[len(a):])) >= d - 1e-9
    return (k + 1) / (n + 1)
for b in brains:
    print(b, ' '.join(f"style{s}: {st.mean(D[b, s]):.2f} (sd {st.pstdev(D[b, s]):.1f}, won {sum(W[b, s])}/{len(W[b, s])})" for s in range(3)))
for i, a in enumerate(brains):
    for b in brains[i + 1:]: print(a, 'vs', b, ' '.join(f"style{s}: p={p(D[a, s], D[b, s]):.4f}" for s in range(3)))
