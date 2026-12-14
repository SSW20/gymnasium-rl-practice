"""Runs inside the editor: imports Saved/DuelAudio/*.wav (make_duel_sounds.py) as /Game/DuelPlay/Audio/*, replacing what is there.

In the editor's Python console: py "E:/EL/RL_UNREAL/Tools/import_duel_sounds.py"
"""
from pathlib import Path

import unreal

FOLDER = "/Game/DuelPlay/Audio"
source = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir())) / "DuelAudio"
tasks = []
for wav in sorted(source.glob("*.wav")):
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", str(wav))
    task.set_editor_property("destination_path", FOLDER)
    task.set_editor_property("automated", True)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("save", False)
    tasks.append(task)
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
done = 0
for task in tasks:
    path = f"{FOLDER}/{Path(task.get_editor_property('filename')).stem}"
    wave = unreal.load_asset(path)
    if not isinstance(wave, unreal.SoundWave):
        print("FAILED", path)
        continue
    wave.set_editor_property("looping", path.endswith("Amb_Wind"))
    unreal.EditorAssetLibrary.save_asset(path, False)
    done += 1
print(f"imported {done} of {len(tasks)} sounds into {FOLDER}")
