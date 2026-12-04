"""Settings for measuring in PIE: no editor CPU throttling in the background (otherwise PIE runs at ~3 fps)."""
import sys, os
sys.path.insert(0, os.path.dirname(__file__))
from duel_session import py
print(py("import unreal\ns = unreal.get_default_object(unreal.load_class(None, '/Script/UnrealEd.EditorPerformanceSettings'))\n"
         "s.set_editor_property('bThrottleCPUWhenNotForeground', False)\nprint(s.get_editor_property('bThrottleCPUWhenNotForeground'))"))
