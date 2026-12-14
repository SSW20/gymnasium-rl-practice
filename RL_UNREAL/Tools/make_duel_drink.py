"""Runs inside the editor: makes /Game/DuelPlay/AS_Duel_Drink, the player drinking from a gourd (the bundle has no such clip).

The katana idle, with the left arm taken from its rest to the belt, to the mouth and back by two-bone IK, the fingers closed
(from the two-handed guard) and the head tipped back while it drinks. The gourd itself is a component (DuelPlayerController).
In the editor's Python console: py "E:/EL/RL_UNREAL/Tools/make_duel_drink.py"
"""
import math

import unreal

M, E, V = unreal.MathLibrary, unreal.AnimPoseExtensions, unreal.Vector
ROOT = "/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/"
BASE, GRIP, OUT = ROOT + "GhostSamurai_APose_Idle", ROOT + "Defense/DefenseR/GhostSamurai_DefenseR_Loop_Root", "/Game/DuelPlay/AS_Duel_Drink"
FPS, LENGTH = 30, 1.5
BELT, LIFT, LOWER = 0.22, 0.45, 1.05   # at the belt; at the mouth from LIFT to LOWER
WORLD = unreal.AnimPoseSpaces.WORLD
LEFT, FRONT, UP = V(1, 0, 0), V(0, 1, 0), V(0, 0, 1)   # the mannequin's component space
options = unreal.AnimPoseEvaluationOptions()


def ease(t, a, b):
    x = min(max((t - a) / (b - a), 0.0), 1.0)
    return x * x * (3 - 2 * x)


def unit(v):
    return M.normal(v)


def flat(v, n):
    return unit(v - n * v.dot(n))


def arc(a, b):
    """The shortest turn from direction a to direction b, as a quaternion."""
    a, b = unit(a), unit(b)
    axis, d = a.cross(b), max(-1.0, min(1.0, a.dot(b)))
    if axis.length() < 1e-6: return unreal.Quat(0, 0, 0, 1)
    axis, h = unit(axis), math.acos(d) / 2
    return unreal.Quat(axis.x * math.sin(h), axis.y * math.sin(h), axis.z * math.sin(h), math.cos(h))


def spin(axis, degrees):
    h = math.radians(degrees) / 2; s = math.sin(h); axis = unit(axis)
    return unreal.Quat(axis.x * s, axis.y * s, axis.z * s, math.cos(h))


base, grip = unreal.load_asset(BASE), unreal.load_asset(GRIP)
grip_pose = E.get_anim_pose_at_time(grip, 0.0, options)
bones = [str(n) for n in E.get_bone_names(grip_pose)]
skeleton = {b: str(unreal.AnimationLibrary.find_bone_path_to_root(base, b)[1]) for b in bones if b not in ("root",)}
arm = ["upperarm_l", "lowerarm_l", "hand_l"]
twists = [b for b in ("lowerarm_twist_01_l", "lowerarm_twist_02_l") if b in bones]
fingers = [b for b in bones if b.endswith("_l") and b.split("_")[0] in ("thumb", "index", "middle", "ring", "pinky") and "metacarpal" not in b]
changed = ["neck_01", "head"] + arm + twists + fingers
keys = {b: ([], [], []) for b in changed}
frames = round(LENGTH * FPS)

for frame in range(frames + 1):
    t = frame / FPS
    pose = E.get_anim_pose_at_time(base, t % base.get_play_length(), options)
    W = {b: E.get_bone_pose(pose, b, WORLD) for b in set(changed) | {skeleton[b] for b in changed} | {"index_01_l", "middle_01_l", "pinky_01_l"}}
    local = {b: M.make_relative_transform(W[b], W[skeleton[b]]) for b in changed}

    # The head: tipped back while it drinks.
    tip = ease(t, 0.3, 0.55) * (1 - ease(t, 0.95, 1.25))
    for b, degrees in (("neck_01", 7.0), ("head", 13.0)):
        w = M.compose_transforms(local[b], W[skeleton[b]])
        turned = spin(LEFT, degrees) * w.rotation   # about the axis across the body: the face goes up
        W[b] = unreal.Transform(); W[b] = M.compose_transforms(local[b], W[skeleton[b]]); W[b].rotation = M.quat_slerp(w.rotation, turned, tip)
        local[b] = M.make_relative_transform(W[b], W[skeleton[b]])
    head = W["head"]
    mouth = head.translation + FRONT * 13.0 + UP * -1.0

    # The hand: rest -> belt -> mouth -> belt -> rest. `along` is where the fingers point, `thumb` the neck of the gourd.
    hand0 = W["hand_l"]
    along0 = unit(W["middle_01_l"].translation - hand0.translation)
    thumb0 = flat(W["index_01_l"].translation - W["pinky_01_l"].translation, along0)

    def turn(along, thumb):
        thumb = flat(thumb, along)
        q = arc(along0, along)
        return arc(q.rotate_vector(thumb0), thumb) * q if q.rotate_vector(thumb0).dot(thumb) > -0.99 else spin(along, 180) * q

    belt = (W["pelvis"] if "pelvis" in W else E.get_bone_pose(pose, "pelvis", WORLD)).translation + LEFT * 24 + FRONT * 12 + UP * 4
    back = flat(FRONT * -1.0 + UP * -0.45, LEFT)
    at_mouth = turn(flat(UP + FRONT * -0.45, back), back)
    at_belt = turn(unit(FRONT + UP * -0.3 + LEFT * -0.3), UP)
    # the gourd's neck end is at the mouth: the hand holds it 17 cm further along its axis, 9 cm from the wrist along the fingers
    hold = mouth - back * 15.0 - flat(UP + FRONT * -0.45, back) * 8.5 + LEFT * 3.5
    sip = 1.2 * math.sin(max(0.0, t - LIFT) * 2 * math.pi / 0.3) * tip
    to_belt, to_mouth = ease(t, 0.0, BELT), ease(t, BELT - 0.04, LIFT)
    if t > LOWER: to_mouth, to_belt = 1 - ease(t, LOWER, 1.28), 1 - ease(t, 1.22, LENGTH)
    place = hand0.translation * (1 - to_belt) + belt * to_belt
    place = place * (1 - to_mouth) + (hold + UP * sip) * to_mouth + (FRONT * 9 + LEFT * 5) * (4 * to_mouth * (1 - to_mouth))
    facing = M.quat_slerp(M.quat_slerp(hand0.rotation, at_belt * hand0.rotation, to_belt), at_mouth * hand0.rotation, to_mouth)

    # Two bones, the elbow out to the side and down.
    shoulder, elbow0 = W["upperarm_l"].translation, W["lowerarm_l"].translation
    upper, lower = (elbow0 - shoulder).length(), (hand0.translation - elbow0).length()
    reach = place - shoulder; d = min(max(reach.length(), abs(upper - lower) + 1), upper + lower - 0.5); axis = unit(reach)
    pole0 = flat(elbow0 - shoulder, unit(hand0.translation - shoulder)) if to_belt < 1 else None
    pole = LEFT * 0.75 + UP * -0.75 + FRONT * 0.15
    if pole0 is not None: pole = pole0 * (1 - to_belt) + unit(pole) * to_belt
    pole = flat(pole, axis)
    c = (upper * upper + d * d - lower * lower) / (2 * upper * d)
    elbow = shoulder + axis * (upper * c) + pole * (upper * math.sqrt(max(0.0, 1 - c * c)))
    wrist = shoulder + axis * d
    q_up = arc(elbow0 - shoulder, elbow - shoulder) * W["upperarm_l"].rotation
    q_low0 = arc(elbow0 - shoulder, elbow - shoulder) * W["lowerarm_l"].rotation
    q_low = arc(arc(elbow0 - shoulder, elbow - shoulder).rotate_vector(hand0.translation - elbow0), wrist - elbow) * q_low0
    W["upperarm_l"] = unreal.Transform(shoulder, M.quat_rotator(q_up), V(1, 1, 1))
    W["lowerarm_l"] = unreal.Transform(elbow, M.quat_rotator(q_low), V(1, 1, 1))
    old_hand = local["hand_l"]
    W["hand_l"] = unreal.Transform(wrist, M.quat_rotator(facing), V(1, 1, 1))
    for b in arm: local[b] = M.make_relative_transform(W[b], W[skeleton[b]])
    # the forearm's twist bones take most of the hand's roll
    roll = local["hand_l"].rotation * old_hand.rotation.inversed()
    angle = math.degrees(2 * math.atan2(roll.x, roll.w)); angle = (angle + 180) % 360 - 180
    for b, share in zip(twists, (0.7, 0.35)):
        q = spin(V(1, 0, 0), angle * share) * local[b].rotation
        local[b] = unreal.Transform(local[b].translation, M.quat_rotator(q), V(1, 1, 1))
    close = ease(t, 0.12, BELT + 0.04) * (1 - ease(t, 1.24, 1.42))
    for b in fingers:
        g = M.make_relative_transform(E.get_bone_pose(grip_pose, b, WORLD), E.get_bone_pose(grip_pose, skeleton[b], WORLD))
        local[b] = unreal.Transform(local[b].translation, M.quat_rotator(M.quat_slerp(local[b].rotation, g.rotation, close)), V(1, 1, 1))
    if frame in (0, 7, 14, 24, 34, 45): print("DRINK t=%.2f roll=%.0f hand=%s elbow=%s mouth=%s" % (t, angle, wrist, elbow, mouth))
    for b in changed:
        p, q, s = keys[b]; p.append(local[b].translation); q.append(local[b].rotation); s.append(V(1, 1, 1))

# Every other bone keeps the idle: its poses are sampled too, so the clip has its own length.
rest = [b for b in bones if b not in changed and b in {str(n) for n in unreal.AnimationLibrary.get_animation_track_names(base)}]
for b in rest: keys[b] = ([], [], [])
for frame in range(frames + 1):
    for b, x in zip(rest, unreal.AnimationLibrary.get_bone_poses_for_time(base, rest, (frame / FPS) % base.get_play_length(), False)):
        p, q, s = keys[b]; p.append(x.translation); q.append(x.rotation); s.append(x.scale3d)

if unreal.EditorAssetLibrary.does_asset_exist(OUT): clip = unreal.load_asset(OUT)
else: clip = unreal.EditorAssetLibrary.duplicate_asset(BASE, OUT)
c = clip.controller if hasattr(clip, "controller") else clip.get_editor_property("controller")
c.open_bracket("drink", False)
c.remove_all_bone_tracks(False)
c.set_frame_rate(unreal.FrameRate(FPS, 1), False)
c.set_number_of_frames(unreal.FrameNumber(frames), False)
for b, (p, q, s) in keys.items():
    c.add_bone_curve(b, False)
    if not c.set_bone_track_keys(b, p, q, s, False): print("DRINK FAILED TRACK", b)
c.close_bracket(False)
unreal.EditorAssetLibrary.save_asset(OUT, False)
print("DRINK DONE", clip.get_play_length(), len(keys))
