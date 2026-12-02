import numpy as np

from fighter_state import (
    FighterState,
    AttackData,
    incoming_threat,
)
from opening_table import (
    DISTANCE_BANDS,
    SECTORS,
    PLAYER_STATES,
    OPENING_ACTIONS,
    create_opening_table,
    movement_decision,
    opening_action_mask,
    opening_best_value,
    choose_opening_action,
    opening_state,
)
from opening_turn import (
    OpeningTurn,
)
from boss_env import (
    BossDodgeEnv,
)
from legacy_training import (
    get_q_value,
    update_q_value,
    run_legacy_training,
)


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser()
    parser.add_argument("--legacy", action="store_true", help="기존 1차원 Q-learning 실행")
    parser.add_argument("--ranges", nargs=3, type=float, default=(1, 2, 4),
                        help="공방 시작 표의 거리 경계 3개 (기본값은 실습용)")
    args = parser.parse_args()
    if args.legacy:
        run_legacy_training()
    else:
        env = BossDodgeEnv()
        env.reset(seed=42)
        q_open = create_opening_table()
        row = opening_state(env.boss, env.player, args.ranges)
        band, sector, phase, risk = row
        print("공방 시작 Q-table", q_open.shape)
        print("거리 경계", tuple(args.ranges), "| 초기 행", row,
              DISTANCE_BANDS[band], SECTORS[sector], PLAYER_STATES[phase], ("체간 여유", "체간 위험")[risk])
        mask = opening_action_mask(env.boss, env.player)
        for index in np.flatnonzero(mask):
            print(index, OPENING_ACTIONS[index], float(q_open[row][index]))
        action = choose_opening_action(q_open[row], mask, env.np_random)
        if action is not None:
            print("시작 행동 선택:", OPENING_ACTIONS[action])
        env.close()
