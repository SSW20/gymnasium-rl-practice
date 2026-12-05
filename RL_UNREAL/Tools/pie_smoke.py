"""PIE smoke test: start Play In Editor, run ~3 s, stop, quit. Run with:
UnrealEditor.exe RL_UNREAL.uproject -ExecutePythonScript=Tools/pie_smoke.py -abslog=<log>"""
import unreal, time

state = {"t0": None, "phase": "start", "handle": None}

def log(msg):
    unreal.log("PIE_SMOKE " + msg)

def tick(dt):
    sub = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if state["phase"] == "start":
        log("requesting PIE, map=%s" % unreal.EditorLevelLibrary.get_editor_world().get_name())
        sub.editor_request_begin_play()
        state["phase"] = "wait_begin"
        state["t0"] = time.time()
    elif state["phase"] == "wait_begin":
        if sub.is_in_play_in_editor():
            log("PIE running")
            state["phase"] = "running"
            state["t0"] = time.time()
        elif time.time() - state["t0"] > 60:
            log("PIE did not start"); state["phase"] = "quit"
    elif state["phase"] == "running":
        if time.time() - state["t0"] >= 3.0:
            world = unreal.EditorLevelLibrary.get_game_world()
            log("game world=%s actors=%d" % (world.get_name(), len(unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor))))
            sub.editor_request_end_play()
            state["phase"] = "wait_end"
    elif state["phase"] == "wait_end":
        if not sub.is_in_play_in_editor():
            log("PIE stopped"); state["phase"] = "quit"
    elif state["phase"] == "quit":
        unreal.unregister_slate_post_tick_callback(state["handle"])
        unreal.SystemLibrary.execute_console_command(None, "QUIT_EDITOR")

state["handle"] = unreal.register_slate_post_tick_callback(tick)
