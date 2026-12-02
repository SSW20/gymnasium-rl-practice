"""python defense_sim.py 로 실행. 모든 거리·프레임·피해량은 합성 실험값이다."""
from collections import Counter

import numpy as np

from defense_table import DEFENSE_ACTIONS, create_defense_table, defense_action_mask, defense_state
from fighter_state import FighterState
from opening_table import choose_opening_action
from opening_turn import OpeningTurn


def exchange(q, rng, policy_rng, policy, training=False):
    # 한 판은 두 번 베는 공방이다. 평가 정책끼리 동일한 위치·속도·칼 경로를 받는다.
    sector = rng.integers(4) * np.pi / 2
    forward = np.array([np.cos(sector), np.sin(sector)])
    side = np.array([-forward[1], forward[0]])
    distance = rng.choice([0.75, 1.5, 3., 4.5])
    player = FighterState(tuple(distance * forward), 0, 100, "attack")
    boss = FighterState((0., 0.), 0, 100, "idle", posture=rng.choice([2., 10.]))
    first = int(rng.choice([3, 5, 8]))
    contacts = (first, first + int(rng.choice([3, 6])))
    drift = rng.choice([-1., 1.], size=2)
    width = rng.choice([0.6, 1.2], size=2)
    sliding = rng.integers(2, size=2)
    outcomes = Counter()
    frame = 0

    def state():
        # 모든 공격은 2프레임째 같은 휘두르기 자세를 보인다. 숨은 타격 시각과 독립이다.
        phase = "windup" if frame < 2 else "swing"
        return defense_state(boss, player, (1, 2, 4), phase, 2.)

    while frame < contacts[-1] and boss.posture > 0:
        row = state()
        mask = defense_action_mask(boss, player, visible_threat=True)
        if policy == "guard":
            index = 1
        else:
            epsilon = 1. if policy == "random" else (0.2 if training else 0.)
            index = choose_opening_action(q[row], mask, policy_rng, epsilon)
        outcomes["action_" + DEFENSE_ACTIONS[index]] += 1
        turn = OpeningTurn(row, index)
        start = frame
        boss.start(DEFENSE_ACTIONS[index])
        # 가드는 이번 콤보 동안 유지한다. 회피는 5프레임, 기다리기는 2프레임을 소비한다.
        end = (start + 2, contacts[-1], start + 5, start + 5, start + 5)[index]
        reaction = None
        while frame < end:
            frame += 1
            age = frame - start
            if boss.posture == 0:
                pass  # 그로기 중에는 움직일 수 없고 남은 타격은 계속 판정한다.
            elif reaction == "slide":
                boss.position = tuple(np.add(boss.position, (0., 0.25)))
            elif index >= 2 and age <= 4:
                step = ((-0.35, 0.), (0., 0.35), (0., -0.35))[index - 2]
                boss.position = tuple(np.add(boss.position, step))
            if frame not in contacts:
                continue
            hit = contacts.index(frame)
            # 칼의 궤적을 길이가 유한한 직사각형으로 근사한다. 회피 무적은 없다.
            pos = np.asarray(boss.position)
            touches = (abs(pos @ forward) <= 1.1
                       and abs(pos @ side - 0.4 * drift[hit]) <= width[hit])
            if not touches:
                outcomes["miss"] += 1
            elif boss.posture > 0 and index == 1 and reaction is None and 2 <= age <= 3:
                outcomes["parry"] += 1
                reaction = "slide" if sliding[hit] else "stationary"
                end = frame + (6 if reaction == "slide" else 3)
            elif boss.posture > 0 and index == 1 and reaction is None and age >= 7:
                outcomes["guard"] += 1
                turn.record_hit(boss, player, posture_loss=2)
            else:
                outcomes["hit"] += 1
                turn.record_hit(boss, player, received=4, posture_loss=5)
            if boss.posture == 0:
                outcomes["groggy"] = 1
                end = contacts[-1]
        # 그로기가 되어도 남은 콤보 피해까지 같은 선택에 귀속한다.
        done = boss.posture == 0 or frame >= contacts[-1]
        if not done:
            boss.start("idle")
        if training:
            future = 0 if done else q[state()][defense_action_mask(boss, player, True)].max()
            turn.settle(q, next_best=future, elapsed_frames=frame-start)
        outcomes["loss"] -= turn.reward
    return outcomes


if __name__ == "__main__":
    for seed in (42, 43, 44):
        q = create_defense_table()
        world = np.random.default_rng(seed)
        decisions = np.random.default_rng(seed + 100)
        for _ in range(10000):
            exchange(q, world, decisions, "learned", training=True)
        for policy in ("guard", "random", "learned"):
            world = np.random.default_rng(1000)
            decisions = np.random.default_rng(2000)
            total = Counter()
            for _ in range(1500):
                total.update(exchange(q, world, decisions, policy))
            print(seed, policy, dict(total))
